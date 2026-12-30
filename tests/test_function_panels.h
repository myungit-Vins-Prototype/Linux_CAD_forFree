#include <QStyleHints>
#include <QStyleOptionButton>
#include <QStyleOptionSpinBox>
#include <QToolButton>

static void functionPanelsReview() {
    using namespace ForgeCad;
    // Un dialogo inatteso non deve lasciare il runner nel suo event loop.
    bool timedOut = false;
    QTimer watchdog;
    watchdog.setInterval(5000);
    QObject::connect(&watchdog, &QTimer::timeout, [&] {
        timedOut = true;
        for (auto *top : QApplication::topLevelWidgets()) {
            const auto dialogs = top->findChildren<QDialog *>();
            for (auto *opened : dialogs) if (opened->isVisible()) opened->reject();
            if (auto *opened = qobject_cast<QDialog *>(top); opened && opened->isVisible()) opened->reject();
        }
    });
    watchdog.start();
    // Chiavi temporanee univoche: nessuna preferenza utente viene sovrascritta.
    const QString token = QStringLiteral("review-panels-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    struct SettingsCleanup {
        QStringList keys;
        ~SettingsCleanup() { QSettings settings; for (const auto &key : keys) settings.remove(key); }
    } cleanup;
    const auto key = [&](const QString &id) { const auto result = QStringLiteral("view/functionPanelSizes/v2/") + token + id; cleanup.keys.append(result); return result; };
    // Il cambio tema deve aggiornare anche un pannello gia' aperto e i suoi
    // editor; la nuova presentazione non deve duplicare contenuti o bloccare
    // conferma/annullamento quando lo spazio disponibile diminuisce.
    {
        struct RestorePalette {
            QPalette saved = QApplication::palette();
            ApplicationThemeMode mode = applicationThemeMode();
            ~RestorePalette() {
                setApplicationThemeMode(*qApp, mode);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
                QMetaObject::invokeMethod(qApp->styleHints(), "colorSchemeChanged", Qt::DirectConnection,
                                         Q_ARG(Qt::ColorScheme, scheme));
#endif
                QApplication::setPalette(saved);
                for (int i=0; i<3; ++i) QApplication::processEvents();
            }
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
            Qt::ColorScheme scheme = qApp->styleHints()->colorScheme();
#endif
        } restore;
        PdfWindow owner;
        auto *themeMenu=owner.findChild<QMenu *>(QStringLiteral("applicationThemeMenu"));
        require(themeMenu && themeMenu->actions().size()==3, "menu Visualizza/Tema nella finestra reale");
        FunctionDialogPanel panel(&owner, false);
        panel.setSizeIdentity(token + "-style");
        auto *fields = panel.createScrollableForm();
        auto *amount = new QDoubleSpinBox(&panel);
        amount->setValue(12.5);
        auto *name = new QLineEdit(QStringLiteral("Profilo 1"), &panel);
        auto *mode = new QComboBox(&panel);
        mode->addItem(QStringLiteral("Distanza"));
        auto *count = new QSpinBox(&panel);
        count->setButtonSymbols(QAbstractSpinBox::NoButtons);
        auto *disabled = new QDoubleSpinBox(&panel); disabled->setEnabled(false);
        auto *enabled = new QCheckBox(QStringLiteral("Opzione"), &panel);
        enabled->setFocusPolicy(Qt::NoFocus);
        auto *faces = new QListWidget(&panel); faces->setMaximumHeight(90);
        auto *face = new QListWidgetItem(QStringLiteral("F0"), faces); face->setCheckState(Qt::Unchecked);
        fields->addRow(QStringLiteral("Facce"), faces);
        fields->addRow(QStringLiteral("Valore"), amount); fields->addRow(disabled); fields->addRow(enabled);
        fields->addRow(QStringLiteral("Nome"), name);
        fields->addRow(QStringLiteral("Tipo"), mode);
        fields->addRow(QStringLiteral("Numero"), count);
        QVector<FunctionMessage *> messages;
        for (auto role : {FunctionMessageRole::Information, FunctionMessageRole::Success, FunctionMessageRole::Error, FunctionMessageRole::Hint}) {
            auto *message = new FunctionMessage(QStringLiteral("Stato della funzione"), &panel);
            setFunctionMessageRole(message,role);
            fields->addRow(message); messages.append(message);
        }
        const auto luminance = [](const QColor &c) {
            const auto linear = [](double v) {return v <= .04045 ? v/12.92 : std::pow((v+.055)/1.055,2.4);};
            return .2126*linear(c.redF())+.7152*linear(c.greenF())+.0722*linear(c.blueF());
        };
        auto *actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &panel);
        fields->addRow(actions);
        panel.setPanelOpacity(100);
        owner.show(); panel.show(); QApplication::processEvents();
        for (bool dark : {true, false, true}) {
            themeMenu->actions()[dark ? 2 : 1]->trigger();
            for (int i=0; i<3; ++i) QApplication::processEvents();
            require((panel.panelColor().lightness() < 128) == dark
                    && (amount->palette().color(QPalette::Base).lightness() < 128) == dark,
                    "pannello ed editor aperti seguono entrambe le transizioni del tema");
            require(std::abs(amount->palette().color(QPalette::Text).lightness()
                             - amount->palette().color(QPalette::Base).lightness()) > 100,
                    "testo dei campi leggibile nei due temi");
            require(disabled->palette().color(QPalette::Disabled, QPalette::Text)
                    != amount->palette().color(QPalette::Active, QPalette::Text), "campi disabilitati distinguibili");
            require(faces->palette().color(QPalette::Base) == amount->palette().color(QPalette::Base), "elenchi con lo stesso fondo dei campi");
            // Un pixel per punto logico evita errori di arrotondamento a scala frazionaria.
            const auto checkCorners = [](QWidget *widget, bool arrows) {
                QImage image(widget->size(), QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                widget->render(&image);
                for (int y : {0, image.height()-1}) {
                    const auto edge = image.pixelColor(image.width()/2, y);
                    require(image.pixelColor(0, y) != edge && (image.pixelColor(image.width()-1, y) == edge) == arrows,
                            "angoli arrotondati salvo il lato delle frecce numeriche");
                }
            };
            checkCorners(amount, true);
            checkCorners(disabled, true);
            checkCorners(count, false);
            checkCorners(name, false);
            checkCorners(mode, false);
            checkCorners(actions->button(QDialogButtonBox::Ok), false);
            QStyleOptionSpinBox spin;
            spin.initFrom(amount);
            spin.buttonSymbols = amount->buttonSymbols();
            spin.stepEnabled = QAbstractSpinBox::StepUpEnabled | QAbstractSpinBox::StepDownEnabled;
            for (auto part : {QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown}) {
                const auto button = amount->style()->subControlRect(QStyle::CC_SpinBox, &spin, part, amount);
                const auto icon = amount->grab(button.adjusted(3, 1, -3, -1)).toImage();
                require(std::abs(icon.pixelColor(icon.width()/2, icon.height()/2).lightness()
                                 - icon.pixelColor(0, 0).lightness()) > 60, "freccia numerica visibile");
                QTest::mouseClick(amount, Qt::LeftButton, Qt::NoModifier, button.center());
                require(amount->value() == (part == QStyle::SC_SpinBoxUp ? 13.5 : 12.5), "clic freccia numerica");
            }
            for (auto *message : messages) {
                const double foreground=luminance(message->palette().color(QPalette::Text));
                const double background=luminance(panel.panelColor());
                require((std::max(foreground,background)+.05)/(std::min(foreground,background)+.05) >= 4.5,
                        "messaggi semantici leggibili e aggiornati al cambio tema");
            }
            // Confronta pixel realmente disegnati, non la sola palette: il bug
            // produceva nero su nero negli elenchi e bianco su bianco nei box.
            const auto readableCheck = [&](auto capture, auto setState) {
                setState(Qt::Unchecked); const auto empty = capture().convertToFormat(QImage::Format_RGB32);
                setState(Qt::Checked); const auto checked = capture().convertToFormat(QImage::Format_RGB32);
                int contrasting = 0;
                for (int y=0; y<empty.height(); ++y) for (int x=0; x<empty.width(); ++x) {
                    const auto a=empty.pixelColor(x,y), b=checked.pixelColor(x,y);
                    if (std::max({std::abs(a.red()-b.red()), std::abs(a.green()-b.green()), std::abs(a.blue()-b.blue())}) > 100) ++contrasting;
                }
                return contrasting >= 6;
            };
            QStyleOptionButton option; option.initFrom(enabled); option.rect=enabled->rect();
            const auto indicator=enabled->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, enabled);
            require(readableCheck([&]{return enabled->grab(indicator).toImage();}, [&](Qt::CheckState state){enabled->setCheckState(state);}), "spunta normale contrastata nei due temi");
            auto row=faces->visualItemRect(face); row.setWidth(faces->style()->pixelMetric(QStyle::PM_IndicatorWidth)+8);
            require(readableCheck([&]{return faces->viewport()->grab(row).toImage();}, [&](Qt::CheckState state){face->setCheckState(state);}), "spunta elenco contrastata nei due temi");
            const auto qa=qEnvironmentVariable("FORGECAD_PANEL_REVIEW_OUTPUT");
            if (!qa.isEmpty()) {
                QDir().mkpath(qa);
                require(panel.grab().save(qa + (dark ? "/checkbox-scuro.png" : "/checkbox-chiaro.png")), "cattura pannello e checkbox");
                themeMenu->ensurePolished(); themeMenu->adjustSize();
                require(themeMenu->grab().save(qa + (dark ? "/menu-scuro.png" : "/menu-chiaro.png")), "cattura menu reale del tema");
            }
        }
        enabled->setChecked(false); enabled->click(); require(enabled->isChecked(), "spunte funzionanti nel contenitore a schede");
        panel.resize(380, 260); QApplication::processEvents();
        require(panel.rect().contains(QRect(actions->mapTo(&panel, QPoint()), actions->size())),
                "azioni raggiungibili nel nuovo layout compatto");
        panel.hide();
    }
    const QString firstKey = key("-extend"), secondKey = key("-network"), thirdKey = key("-poles");
    QSettings settings;
    settings.setValue(firstKey, QSize(430, 320)); settings.setValue(secondKey, QSize(510, 380)); settings.setValue(thirdKey, QSize(600, 440));
    for (const auto &entry : QVector<QPair<QString, QSize>>{{"-extend",{430,320}},{"-network",{510,380}},{"-poles",{600,440}},{"-extend",{430,320}}}) {
        FunctionDialogPanel panel(nullptr, false); panel.setObjectName("surfaceToolDialog");
        panel.setSizeIdentity(token + entry.first); panel.setWindowTitle(QStringLiteral("Titolo variabile, creazione/modifica"));
        panel.createScrollableForm()->addRow(new QLineEdit(&panel)); panel.show(); QApplication::processEvents();
        require(panel.size() == entry.second, "dimensione indipendente dalla classe, objectName e titolo; riapertura stabile");
        panel.hide();
    }
    const auto legacy = token + "-legacy";
    const auto legacyKey = QStringLiteral("view/functionPanelSizes/") + legacy; cleanup.keys.append(legacyKey);
    settings.setValue(legacyKey, QSize(455,335)); const auto migratedKey = key("-migrated");
    { FunctionDialogPanel panel(nullptr, false); panel.setSizeIdentity(token + "-migrated", {legacy}); panel.show(); QApplication::processEvents();
      require(panel.size()==QSize(455,335) && settings.value(migratedKey).toSize()==QSize(455,335), "migrazione alias esplicito senza eliminare preferenza legacy"); }
    const auto otherLegacy = token + "-other"; const auto otherLegacyKey=QStringLiteral("view/functionPanelSizes/")+otherLegacy; cleanup.keys.append(otherLegacyKey);
    settings.setValue(otherLegacyKey,QSize(500,400));const auto conflictKey=key("-conflict");
    { FunctionDialogPanel panel(nullptr,false);panel.setSizeIdentity(token+"-conflict",{legacy,otherLegacy});panel.show();QApplication::processEvents();
      require(!settings.contains(conflictKey),"preferenze legacy discordanti non migrate arbitrariamente"); }

    QString message = QStringLiteral("Errore: è impossibile completare l’operazione.\n") + QString(1800, QChar('X'));
    for (int i=0;i<80;++i) message += QStringLiteral("\nRiga %1: dettaglio completo, accenti àèìòù.").arg(i);
    FunctionDialogPanel dialog(nullptr,false);dialog.setSizeIdentity(token+"-diagnostic");auto *form=dialog.createScrollableForm();
    for(int i=0;i<12;++i)form->addRow(QString::number(i),new QLineEdit(&dialog));
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
    bool diagnosticOk=false;
    QTimer::singleShot(0,&dialog,[&]{
        dialog.resize(380,260);QApplication::processEvents();const auto before=dialog.size();
        buttons->button(QDialogButtonBox::Ok)->click();QApplication::processEvents();
        auto *text=dialog.findChild<QPlainTextEdit *>("functionApplyError");
        if(text){
            auto *scroll=dialog.findChild<QScrollArea *>("functionDialogScroll");QApplication::processEvents();
            const auto complete=text->toPlainText();text->selectAll();
            diagnosticOk=text->isReadOnly()&&text->lineWrapMode()==QPlainTextEdit::NoWrap&&complete.startsWith(message)
                &&text->horizontalScrollBar()->maximum()>0&&text->verticalScrollBar()->maximum()>0
                &&text->textCursor().selectedText().replace(QChar::ParagraphSeparator,'\n')==complete
                &&scroll&&!scroll->isAncestorOf(text)&&dialog.size()==before&&buttons->isVisibleTo(&dialog)
                &&dialog.rect().contains(QRect(buttons->mapTo(&dialog,QPoint()),buttons->size()));
            if(QGuiApplication::platformName()==QStringLiteral("offscreen")){text->copy();diagnosticOk=diagnosticOk&&QApplication::clipboard()->text()==complete;}
            text->setPlainText(QStringLiteral("Errore breve"));QApplication::processEvents();diagnosticOk=diagnosticOk&&dialog.size()==before;
        }
        dialog.reject();
    });
    require(!ForgeCad::Gui::runUntilApplied(dialog,form,buttons,[&]{return message;})&&diagnosticOk,
            "errore completo selezionabile/copiabile, scorrimento H/V e pulsanti accessibili senza ridimensionare");

    QMainWindow window;CadViewport viewport(&window);viewport.setMinimumSize(0,0);window.setCentralWidget(&viewport);window.resize(960,720);window.show();QApplication::processEvents();
    FunctionDialogPanel embedded(&viewport,false);embedded.setSizeIdentity(token+"-poles");embedded.createScrollableForm()->addRow(new QLineEdit(&embedded));embedded.show();QApplication::processEvents();
    const auto preferred=embedded.size();window.resize(520,400);QApplication::processEvents();
    require(embedded.size().width()<preferred.width()&&settings.value(thirdKey).toSize()==QSize(600,440),"viewport piccolo non sovrascrive dimensione preferita");
    window.resize(960,720);QApplication::processEvents();require(embedded.size()==preferred,"ritorno alla dimensione preferita quando il viewport cresce");embedded.hide();
    {
        const QString constraintKey = QStringLiteral("view/") + token + "-constraints";
        const QString commandKey = QStringLiteral("view/") + token + "-command";
        const QRect savedConstraints(600, 150, 320, 420);
        cleanup.keys.append({constraintKey, constraintKey + "DockSide", constraintKey + "FullHeight",
                            commandKey + "DockSide", commandKey + "FullHeight"});
        settings.setValue(constraintKey, savedConstraints);
        settings.setValue(commandKey + "DockSide", 2);
        settings.setValue(commandKey + "FullHeight", true);
        FloatingPanel constraints(&viewport, QStringLiteral("Vincoli"), constraintKey, {320, 420});
        constraints.show();
        FunctionDialogPanel command(&viewport, true, commandKey);
        command.createScrollableForm()->addRow(new QLineEdit(&command));
        command.show();
        QApplication::processEvents();
        require(command.dockSide() == 2 && command.fullHeight() && constraints.dockSide() == 0 && !constraints.fullHeight(),
                "aggancio e altezza del pannello Vincoli separati da quelli del comando");
        require(constraints.geometry() == savedConstraints && !command.geometry().intersects(constraints.geometry()),
                "comando riposizionato accanto ai Vincoli con aggancio destro coincidente");
        window.resize(520, 400);
        QApplication::processEvents();
        require(!constraints.isVisible() && command.isVisible(),
                "poco spazio nasconde temporaneamente Vincoli conservando il comando accessibile");
        command.hide();
        QApplication::processEvents();
        require(!viewport.sketchModeActive() && constraints.isVisible(),
                "Vincoli aperto esplicitamente fuori schizzo riappare alla chiusura del comando");
        window.resize(960, 720);
        QApplication::processEvents();
        require(settings.value(constraintKey).toRect() == savedConstraints,
                "nascondere e ripristinare Vincoli non riscrive il rettangolo preferito");
        constraints.setDockSide(1);
        constraints.setFullHeight(true);
        require(settings.value(constraintKey + "DockSide").toInt() == 1
                && settings.value(constraintKey + "FullHeight").toBool()
                && settings.value(constraintKey).toRect() == savedConstraints
                && settings.value(commandKey + "DockSide").toInt() == 2,
                "spostamento e altezza piena dei Vincoli scrivono soltanto le proprie preferenze");
    }
    // Estensione e poli richiedono una superficie valida prima di mostrare il pannello.
    DocumentState document;
    ExtrusionObject source;
    source.feature = BodyFeature::Imported;
    source.name = QStringLiteral("Superficie NURBS di prova");
    source.importData = QByteArray::fromStdString(Kernel::writeStep({{"NURBS", surface_fixture::patch(), false, {0,0,0}, nullptr, {}}}));
    document.extrusions.append(source);
    viewport.loadDocument(document);
    require(!viewport.extrusions().isEmpty() && viewport.extrusions().front().forgeBody
            && !surfaceBasisHash(viewport.extrusions().front().forgeBody).isEmpty(), "fixture NURBS disponibile per i pannelli reali");
    for(int mode=0;mode<3;++mode){
        ExtrusionObject definition;definition.feature=BodyFeature::SurfaceTools;definition.surfaceTool.mode=mode;definition.firstBody=0;bool checked=false;
        QTimer closePanel;
        QObject::connect(&closePanel,&QTimer::timeout,&window,[&]{
            auto *opened=window.findChild<QDialog *>("surfaceToolDialog");auto *panel=dynamic_cast<FunctionDialogPanel *>(opened);
            if(panel && panel->isVisible()){
                const QStringList ids{"surface-extend-to","surface-network","surface-poles"};
                checked=panel->panelSizeSettingsKey()==QStringLiteral("view/functionPanelSizes/v2/")+ids[mode];
                closePanel.stop();panel->reject();
            }
        });
        closePanel.start(10);
        require(!surfaceToolDialog(&window,&viewport,"Titolo identico",-1,definition,[](const auto &){return QString();})&&checked&&!timedOut,"pannelli reali estensione/rete/poli usano identita semantiche distinte senza timeout");
    }

    // Modifica reale di un piano gia definito: rimozione, riselezione e rollback.
    DocumentState pointsDocument;
    SketchObject points;points.name=QStringLiteral("Punti per il piano");
    points.segments={{{0,0},{10,0}},{{10,0},{0,10}}};
    CurveObject spline;
    spline.tool = DrawingTool::Spline;
    spline.controlPoints = {{-12, 4}, {2, 2}, {-8, 15}};
    recalculateCurve(spline);
    points.curves = {spline};
    pointsDocument.sketches.append(points);viewport.loadDocument(pointsDocument);
    viewport.setViewNormal(0);
    viewport.fitAll();
    GeometryRef splineNode;
    splineNode.kind = 6;
    splineNode.index = 0;
    splineNode.element = {1, 0, 1};
    const auto pointRef=[](int segment,int endpoint) {
        GeometryRef ref;ref.kind=6;ref.index=0;ref.element={0,segment,endpoint};return ref;
    };
    ExtrusionObject plane;plane.feature=BodyFeature::DatumPlane;plane.name=QStringLiteral("Piano tre punti");
    plane.datum.mode=1;plane.datum.refs={pointRef(0,0),pointRef(0,1),pointRef(1,1)};
    require(viewport.createBody(plane).isEmpty(),"piano per tre punti esistente prima della modifica");
    const auto original=viewport.extrusions().front();
    const auto sameRef=[](const GeometryRef &a,const GeometryRef &b) {
        return a.kind==b.kind&&a.index==b.index&&a.element==b.element&&a.featureId==b.featureId;
    };
    const auto clickSplineNode = [&](QDialog *dialog) {
        const auto &sketch = viewport.sketches().first();
        const auto &node = sketch.curves.first().controlPoints.at(1);
        const QPoint pixel = viewport.projectWorldPoint(sketchToDisplay(node, sketch)).toPoint();
        require(viewport.rect().contains(pixel), "nodo della spline nella vista");
        QImage annotations(viewport.size(), QImage::Format_ARGB32_Premultiplied);
        annotations.fill(Qt::transparent);
        QPainter painter(&annotations);
        viewport.drawViewportAnnotations(painter);
        painter.end();
        const auto hasRing = [&](int offset) {
            const QColor ring = annotations.pixelColor(pixel - QPoint(0, offset));
            return ring.alpha() > 128 && ring.green() > 170 && ring.blue() > 220;
        };
        require(hasRing(4) || hasRing(5), "nodo interno della spline esplicito durante la scelta del riferimento");
        QMouseEvent move(QEvent::MouseMove, pixel, viewport.mapToGlobal(pixel), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&viewport, &move);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        require(viewport.refHoverValid_ && sameRef(viewport.refHover_, splineNode),
                "hover del nodo interno come riferimento associativo");
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent click(type, pixel, viewport.mapToGlobal(pixel), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&viewport, &click);
        }
        const auto *button = dialog->findChild<QPushButton *>("datumReferencePick1");
        require(button && button->text().startsWith(QStringLiteral("Nodo 2 della spline 1")),
                "il clic sceglie il nodo e lo identifica nel pannello");
    };
    const auto runPlaneEdit=[&](bool accept) {
        bool visited=false,applied=false,valid=false;
        QTimer::singleShot(0,&window,[&] {
            auto *dialog=window.findChild<QDialog *>("datumPlaneDialog");
            require(dialog && dialog->isVisible(),"pannello reale modifica piano aperto");visited=true;
            auto *buttons=dialog->findChild<QDialogButtonBox *>();
            auto *status=dialog->findChild<QPlainTextEdit *>("datumStatus");
            require(viewport.datumPreviewValid_ && viewport.refMarks_.size()==3,"anteprima iniziale e tre punti evidenziati");
            for(int slot=1;slot<=3;++slot) {
                auto *clear=dialog->findChild<QToolButton *>(QStringLiteral("datumReferenceClear%1").arg(slot));
                require(clear && clear->isEnabled(),"punto esistente rimovibile");clear->click();
                require(!clear->isEnabled() && !viewport.datumPreviewValid_ && viewport.refMarks_.size()==3-slot,"rimuovi toglie riferimento, marchio e anteprima");
            }
            buttons->button(QDialogButtonBox::Ok)->click();
            require(!applied && dialog->isVisible() && viewport.referencePicking(),"OK incompleto avvia scelta senza applicare dati vecchi");
            clickSplineNode(dialog);
            for(const auto &ref:QVector<GeometryRef>{pointRef(0,1),pointRef(1,1)}) {
                require(bool(viewport.refPickFinished_),"callback picker disponibile");
                auto callback=viewport.refPickFinished_;callback(true,ref);
            }
            require(viewport.datumPreviewValid_ && viewport.refMarks_.size()==3,"tre punti riselezionati ripristinano anteprima");
            auto *mode=dialog->findChild<QComboBox *>("datumMode");
            mode->setCurrentIndex(0);mode->setCurrentIndex(1);
            require(!viewport.datumPreviewValid_ && viewport.refMarks_.isEmpty(),"cambio tipo non ripristina punti rimossi");
            clickSplineNode(dialog);
            for(const auto &ref:QVector<GeometryRef>{pointRef(0,1),pointRef(1,1)}){auto callback=viewport.refPickFinished_;callback(true,ref);}
            require(status && viewport.datumPreviewValid_,"anteprima valida dopo cambio tipo e completamento");
            const auto qa=qEnvironmentVariable("FORGECAD_UI_PANEL_QA");
            if(!qa.isEmpty())require(window.grab().save(qa+QStringLiteral("/piano-tre-punti.png")),"cattura piano");
            buttons->button(accept?QDialogButtonBox::Ok:QDialogButtonBox::Cancel)->click();
        });
        const bool result=datumDialog(&window,&viewport,QStringLiteral("Modifica piano per tre punti"),0,original,[&](const auto &definition) {
            applied=true;valid=definition.datum.refs.size()==3 && sameRef(definition.datum.refs[0],splineNode)
                && sameRef(definition.datum.refs[1],original.datum.refs[1]) && sameRef(definition.datum.refs[2],original.datum.refs[2]);
            return viewport.updateBody(0,definition);
        });
        require(visited && result==accept && applied==accept && (!accept||valid),"modifica usa solo i nuovi riferimenti confermati");
        require(!viewport.referencePicking() && !viewport.datumPreviewValid_ && viewport.refMarks_.isEmpty(),"chiusura pulisce picker, anteprima e riferimenti");
    };
    runPlaneEdit(false);
    require(sameRef(viewport.extrusions()[0].datum.refs[0],original.datum.refs[0]),"Annulla conserva il piano originale");
    runPlaneEdit(true);
    require(std::abs(viewport.extrusions()[0].datumFrame.origin[0]-4)<1e-9
        &&std::abs(viewport.extrusions()[0].datumFrame.origin[1]-4)<1e-9,"Conferma rigenera il piano sui nuovi punti");
    viewport.undo();require(sameRef(viewport.extrusions()[0].datum.refs[0],original.datum.refs[0]),"Undo ripristina i punti originali");
    viewport.redo();require(sameRef(viewport.extrusions()[0].datum.refs[0],splineNode),"Redo ripristina il punto sostituito");
    QTemporaryDir savedPlane;const auto planePath=savedPlane.filePath(QStringLiteral("piano.prt"));
    require(saveDocumentFile(planePath,viewport.currentDocument(),false).isEmpty(),"salvataggio piano modificato");
    DocumentState decodedPlane;require(loadDocumentFile(planePath,decodedPlane).isEmpty()
        && sameRef(decodedPlane.extrusions[0].datum.refs[0],splineNode),"riapertura conserva il nodo della spline");
    auto &movedSpline = decodedPlane.sketches[0].curves[0];
    movedSpline.controlPoints[1] = {5, 2};
    recalculateCurve(movedSpline);
    CadViewport rebuiltPlane;
    rebuiltPlane.loadDocument(decodedPlane);
    require(rebuiltPlane.rebuildAllFeatures() == 0 && rebuiltPlane.extrusions()[0].datumValid
            && std::abs(rebuiltPlane.extrusions()[0].datumFrame.origin[0] - 5) < 1e-9,
            "il piano rigenerato segue il nodo interno spostato");

    // Quota associativa della parallela su un estremo di schizzo in vista.
    {
        DocumentState state;
        SketchObject profile;
        profile.customFrame = true;
        profile.frame.origin[2] = 7;
        profile.segments = {{{4, 3}, {10, 4}}};
        state.sketches = {profile};
        viewport.loadDocument(state);
        viewport.setViewNormal(0);
        viewport.fitAll();
        GeometryRef xy; xy.kind = 1; xy.index = 0;
        ExtrusionObject datum;
        datum.feature = BodyFeature::DatumPlane;
        datum.datum.refs = {xy};
        datum.datum.distance = -3;
        const auto draw = [&] {
            QImage image(viewport.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            viewport.drawFeatureHandle(painter);
        };
        QTimer::singleShot(0, &window, [&] {
            auto *panel = window.findChild<QDialog *>("datumPlaneDialog");
            auto *distance = panel->findChild<QDoubleSpinBox *>("datumDistance");
            auto *reverse = panel->findChild<QPushButton *>("datumReverse");
            draw();
            require(reverse->isChecked() && distance->value()==3 && viewport.featureHandleBox_->value()==3
                    && viewport.featureHandlePath_.size()==2, "distanza negativa storica in valore assoluto");
            viewport.featureHandleBox_->setValue(5);
            require(distance->value()==5 && viewport.datumPreviewFrame_.origin[2]==-5, "quota in vista conserva il verso");
            reverse->click();
            require(viewport.datumPreviewFrame_.origin[2]==5 && viewport.datumPreviewFrame_.normal[2]==1,
                    "inversione della distanza indipendente dalla normale");
            const auto snap = [&] {
                auto *button = panel->findChild<QPushButton *>("datumReferencePick2");
                button->click();
                require(button->property("functionPickActive").toBool() && viewport.referencePicking(), "punto facoltativo attivo");
                const QPoint pixel = viewport.projectWorldPoint(sketchToDisplay({10,4}, viewport.sketches_.first())).toPoint();
                for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    QMouseEvent click(type, pixel, viewport.mapToGlobal(pixel), Qt::LeftButton,
                                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(&viewport, &click);
                }
                draw();
                require(distance->value()==7 && distance->isReadOnly() && viewport.featureHandleBox_->isReadOnly()
                        && !viewport.featureHandleAt(viewport.featureHandlePath_.last()), "snap associativo senza trascinamento accidentale");
            };
            snap();
            panel->findChild<QToolButton *>("datumReferenceClear2")->click();
            require(distance->value()==7 && !distance->isReadOnly() && !viewport.featureHandleBox_->isReadOnly(),
                    "sgancio conserva valore e riabilita editor");
            snap();
            reverse->click();
            require(viewport.datumPreviewFrame_.origin[2]==-7, "punto riflesso rispetto al piano");
            panel->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        require(datumDialog(&window, &viewport, "Parallelo", -1, datum,
                            [&](const auto &d) { return viewport.createBody(d); }), "conferma parallela");
        require(!viewport.featureHandleChanged_ && viewport.featureHandleBox_->isHidden(), "chiusura libera la maniglia");
        QByteArray data;
        DocumentState loaded;
        require(encodeDocument(viewport.documentState(),data,false).isEmpty() && decodeDocument(data,loaded).isEmpty()
                && loaded.extrusions.first().datum.oppositePoint, "codec del punto e del verso");
        loaded.sketches[0].frame.origin[2] = -9;
        viewport.loadDocument(loaded);
        require(!viewport.rebuildAllFeatures() && viewport.extrusions_[0].datumFrame.origin[2]==9
                && viewport.extrusions_[0].datum.distance==9, "il punto attraversa il piano e la quota si aggiorna");
        auto missing = loaded.extrusions.first().datum;
        missing.refs[1].element.element = 20;
        SketchFrame frame;
        require(!viewport.previewDatum(missing, -1, frame, nullptr), "nessun ripiego sulla quota precedente se manca il punto");
        GeometryRef axis; axis.kind = 2; axis.index = 0;
        datum.datum.mode = 5;
        datum.datum.refs = {xy, axis};
        datum.datum.angle = -30;
        viewport.setViewNormal(2);
        QTimer::singleShot(0, &window, [&] {
            auto *panel = window.findChild<QDialog *>("datumPlaneDialog");
            auto *angle = panel->findChild<QDoubleSpinBox *>("datumAngle");
            draw();
            require(viewport.featureHandlePath_.size()>3 && viewport.featureHandleBox_->value()==30
                    && angle->value()==30 && !viewport.featureHandleBox_->isReadOnly(), "arco e angolo assoluto");
            viewport.featureHandleBox_->setValue(60);
            require(angle->value()==60 && viewport.datumPreviewFrame_.normal[1]>.86, "quota angolare in vista");
            panel->findChild<QPushButton *>("datumReverse")->click();
            require(viewport.datumPreviewFrame_.normal[1]<-.86 && angle->value()==60, "verso di inclinazione opposto");
            panel->reject();
        });
        require(!datumDialog(&window, &viewport, "Angolo", -1, datum, [](const auto &) { return QString(); }),
                "annulla piano inclinato");
    }

    DocumentState loftDocument;
    for(double z:{0.,5.}) {
        SketchObject section;section.name=QStringLiteral("Profilo %1").arg(z);section.customFrame=true;
        section.frame.origin[2]=z;
        CurveObject profile;profile.tool=DrawingTool::Nurbs;profile.degree=2;
        profile.controlPoints={{0,0},{2,2},{4,0}};profile.knots={0,0,0,1,1,1};
        section.curves.append(profile);loftDocument.sketches.append(section);
    }
    viewport.loadDocument(loftDocument);
    ExtrusionObject loft;loft.feature=BodyFeature::Loft;loft.loftSurface=true;loft.loftSketches={0,1};
    loft.loftStartContinuity=loft.loftEndContinuity=1;
    require(viewport.createBody(loft).isEmpty(),"loft di superficie per i controlli di verso");
    const auto defaultLoft=viewport.extrusions()[0];
    {
        auto check = defaultLoft;
        check.loftEndContinuity = 2;
        viewport.requestPreview(check, 0);
        const auto &arrows = viewport.surfaceTangencies_;
        require(arrows.size() == 6 && arrows.front().continuity == 1 && arrows.back().continuity == 2,
                "G1 e G2 sui due profili del loft");
        require(arrows.front().direction.z() > .99 && arrows.back().direction.z() < -.99,
                "versi entranti dai due bordi");
        viewport.resize(720, 540);
        viewport.setViewPreset(4);
        viewport.fitAll();
        QImage image(viewport.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        viewport.drawSurfaceTangencies(painter);
        painter.end();
        bool g1 = false, g2 = false;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const auto color = image.pixelColor(x, y);
                g1 |= color == QColor(100, 235, 255);
                g2 |= color == QColor(255, 190, 64);
            }
        require(g1 && g2, "frecce G1 e G2 visibili nel raster");
        const auto screenshot = qEnvironmentVariable("FORGECAD_TANGENCY_OVERLAY");
        if (!screenshot.isEmpty()) require(image.save(screenshot), "cattura frecce di tangenza");
        check.loftStartInfluence = 0;
        check.loftEndContinuity = 0;
        viewport.requestPreview(check, 0);
        require(arrows.empty(), "influenza nulla e G0 senza frecce");
        check.feature = BodyFeature::Ruled;
        GeometryRef ref; ref.kind = 7; ref.index = 0; ref.element = {-1,-1,-1};
        check.ruledFirst = {ref}; ref.index = 1; check.ruledSecond = {ref};
        check.loftStartInfluence = 1;
        check.loftStartContinuity = 2;
        viewport.requestPreview(check, -1);
        require(!arrows.empty() && arrows.front().continuity == 2, "rigata G2 sul primo bordo");
        const auto before = arrows.front();
        check.loftStartReverse = true;
        viewport.requestPreview(check, -1);
        require(!arrows.empty() && distance(before.point, arrows.front().point) < 1e-10
            && dot(before.direction, arrows.front().direction) < -.999, "inversione della rigata sul posto");
        viewport.clearPreview();
        require(arrows.empty(), "chiusura anteprima rigata senza frecce residue");
    }
    auto reverseKey=defaultLoft;reverseKey.loftStartReverse=true;
    require(CadViewport::previewKey(defaultLoft,0)!=CadViewport::previewKey(reverseKey,0),"verso iniziale invalida la cache anteprima");
    reverseKey=defaultLoft;reverseKey.loftEndReverse=true;
    require(CadViewport::previewKey(defaultLoft,0)!=CadViewport::previewKey(reverseKey,0),"verso finale invalida la cache anteprima");
    bool toggled=false;
    QTimer::singleShot(0,&window,[&] {
        auto *dialog=window.findChild<QDialog *>("loftDialog");require(dialog,"pannello loft reale");
        auto *start=dialog->findChild<QPushButton *>("surfaceStartReverse");
        auto *end=dialog->findChild<QPushButton *>("surfaceEndReverse");
        require(start&&end&&start->isEnabled()&&end->isEnabled()&&!start->isChecked()&&!end->isChecked(),"due pulsanti G1 indipendenti");
        start->click();require(start->isChecked()&&!end->isChecked(),"inversione iniziale indipendente");
        require(!viewport.surfaceTangencies_.empty() && viewport.surfaceTangencies_.front().direction.z() < -.99
            && viewport.surfaceTangencies_.back().direction.z() < -.99, "solo la prima freccia cambia verso");
        end->click();end->click();toggled=true;
        const auto qa=qEnvironmentVariable("FORGECAD_UI_PANEL_QA");
        if(!qa.isEmpty()) {
            auto *scroll=dialog->findChild<QScrollArea *>("functionDialogScroll");
            scroll->ensureWidgetVisible(start);QApplication::processEvents();
            require(window.grab().save(qa+QStringLiteral("/loft-inverti-normale.png")),"cattura controllo verso");
        }
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    require(loftDialog(&window,&viewport,QStringLiteral("Modifica loft"),0,defaultLoft,[&](const auto &definition) {
        return viewport.updateBody(0,definition);
    })&&toggled,"Conferma loft con normale iniziale invertita");
    require(viewport.surfaceTangencies_.empty(), "Conferma rimuove le frecce del loft");
    require(viewport.extrusions()[0].loftStartReverse&&!viewport.extrusions()[0].loftEndReverse,"verso salvato nella feature");
    viewport.undo();require(!viewport.extrusions()[0].loftStartReverse,"Undo del verso G1");
    viewport.redo();require(viewport.extrusions()[0].loftStartReverse,"Redo del verso G1");
    QByteArray bytes;require(encodeDocument(viewport.currentDocument(),bytes,false).isEmpty(),"codifica verso formato corrente");
    DocumentState reopened;require(decodeDocument(bytes,reopened).isEmpty()&&reopened.extrusions[0].loftStartReverse
        &&!reopened.extrusions[0].loftEndReverse,"riapertura conserva versi indipendenti");
    auto before=viewport.currentDocument();before.extrusions[0].loftStartReverse=false;
    auto normalized=before;normalized.version.checkinId=QUuid{};normalized.baseCheckinId=QUuid{};normalized.orientation=AxesOrientation{};normalized.lengthUnit=LengthUnit::Millimeter;
    QByteArray oldBytes;require(encodeDocumentDefinition60ForHash(normalized,oldBytes).isEmpty(),"fixture reale formato60");
    DocumentState legacyLoft;require(decodeDocument(oldBytes,legacyLoft).isEmpty()&&!legacyLoft.extrusions[0].loftStartReverse&&!legacyLoft.extrusions[0].loftEndReverse,"file60 conserva il verso automatico precedente");
    const auto oldHash=QCryptographicHash::hash(oldBytes,QCryptographicHash::Sha256);bool matches=false;
    require(drawingModelDefinitionMatches(before,oldHash,matches).isEmpty()&&matches,"tavole con firma60 restano compatibili");
    require(drawingModelDefinitionMatches(viewport.currentDocument(),oldHash,matches).isEmpty()&&!matches,"inversione G1 invalida la vecchia firma della tavola");
    require(!encodeDocumentDefinition53ForHash(viewport.currentDocument(),oldBytes).isEmpty(),"hash storico non ignora nuovi versi");
    auto normalized61=normalized;normalized61.extrusions[0].loftStartReverse=true;
    require(encodeDocumentDefinition61ForHash(normalized61,oldBytes).isEmpty(),"fixture reale formato61");
    const auto hash61=QCryptographicHash::hash(oldBytes,QCryptographicHash::Sha256);
    require(drawingModelDefinitionMatches(viewport.currentDocument(),hash61,matches).isEmpty()&&matches,"tavole con firma61 e verso G1 restano compatibili");
    auto crossHashState=viewport.currentDocument();crossHashState.extrusions[0].loftGuideCrossConditions.resize(1);
    crossHashState.extrusions[0].loftGuideCrossConditions[0].mode=1;
    require(!encodeDocumentDefinition61ForHash(crossHashState,oldBytes).isEmpty(),"firma61 non ignora nuove condizioni delle guide");
    QTimer::singleShot(0,&window,[&] {
        auto *dialog=window.findChild<QDialog *>("loftDialog");require(dialog,"riapertura pannello loft");
        require(dialog->findChild<QPushButton *>("surfaceStartReverse")->isChecked()
            &&!dialog->findChild<QPushButton *>("surfaceEndReverse")->isChecked(),"riapertura pannello conserva lo stato dei pulsanti");
        dialog->findChild<QPushButton *>("surfaceStartReverse")->click();
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
    });
    require(!loftDialog(&window,&viewport,QStringLiteral("Modifica loft"),0,viewport.extrusions()[0],[](const auto &){return QString();})
        &&viewport.extrusions()[0].loftStartReverse,"Annulla non cambia il verso memorizzato");
    {
        QMainWindow owner; CadViewport view;
        for (auto unit : {LengthUnit::Millimeter,LengthUnit::Centimeter,LengthUnit::Meter,LengthUnit::Inch,LengthUnit::Foot}) {
            view.setLengthUnit(unit);
            ExtrusionObject fill;fill.feature=BodyFeature::FillSurface;
            QTimer::singleShot(0,&owner,[&] {
                auto *dialog=owner.findChild<QDialog *>("fillDialog");require(dialog,"pannello riempimento aperto");
                for (const auto &name : {"fillFaceInfluence","fillGuideWeight","fillShapeWeight"}) {
                    auto *spin=dynamic_cast<ExpressionSpinBox *>(dialog->findChild<QDoubleSpinBox *>(name));
                    require(spin && !spin->isLengthMeasurement(),"coefficiente riempimento adimensionale");
                    require(std::abs(spin->valueFromText(QStringLiteral("1"))-1.0)<1e-12,"coefficiente non convertito dalle unita");
                }
                dialog->reject();
            });
            require(!fillDialog(&owner,&view,QStringLiteral("Riempimento"),-1,fill,[](const auto &){return QString();}),"annullamento riempimento senza modifiche");
        }
    }
    previewConsistencyReview();
    functionPanelsLifecycleReview();
    functionPanelConfirmationReview();
    require(!timedOut, "pannelli completati senza intervento del watchdog");
}

static void previewConsistencyReview() {
    QMainWindow owner; CadViewport view;
    DocumentState doc;
    for (double z : {0.,3.}) {
        SketchObject sketch;sketch.name=QStringLiteral("Profilo %1").arg(z);sketch.customFrame=true;sketch.frame.origin[2]=z;
        sketch.segments={{{2,0},{4,0}},{{4,0},{4,2}},{{4,2},{2,2}},{{2,2},{2,0}}};doc.sketches.append(sketch);
    }
    ExtrusionObject box;box.feature=BodyFeature::Primitive;doc.extrusions={box,box};view.loadDocument(doc);
    ExtrusionObject ext;ext.feature=BodyFeature::Extrusion;ext.sketchIndex=0;ext.distance=5;ext.mergeOperation=0;
    QTimer poll;poll.setInterval(10);bool checked=false;
    QObject::connect(&poll,&QTimer::timeout,&owner,[&] {
        if (!view.preview_.valid) return;
        poll.stop();
        auto *combo=owner.findChild<QComboBox *>("extrusionExtent");require(combo,"limite estrusione presente");
        QWidget *ancestor=combo->parentWidget();
        while(ancestor && !dynamic_cast<QDialog *>(ancestor)) ancestor=ancestor->parentWidget();
        auto *panel=dynamic_cast<QDialog *>(ancestor);
        require(panel,"dialogo estrusione presente");
        auto *label=panel->findChild<QPlainTextEdit *>("functionPreviewMessage");
        auto changed=ext;changed.distance=7;view.requestPreview(changed,-1);
        combo->setCurrentIndex(3);
        require(!view.preview_.valid && view.preview_.key.isEmpty() && !view.preview_.geometry,"limite mancante invalida subito forma e chiave");
        require(label->toPlainText().contains(QStringLiteral("seleziona")),"anteprima attende riferimento");
        QTimer::singleShot(150,panel,[&,panel,label] {
            require(!view.preview_.valid && view.preview_.key.isEmpty(),"worker precedente non ripubblica forma superata");
            require(label->toPlainText().contains(QStringLiteral("seleziona")),"stato attesa resta coerente");
            checked=true;panel->reject();
        });
    });
    poll.start();extrusionDialog(&owner,&view,QStringLiteral("Estrusione"),-1,ext,[](const auto &){return QString();});poll.stop();
    require(checked,"regressione estrusione completata");
    QObject::disconnect(&poll,nullptr,&owner,nullptr);
    ExtrusionObject loft;loft.feature=BodyFeature::Loft;
    checked=false;
    QTimer::singleShot(0,&owner,[&] {
        auto *panel=owner.findChild<QDialog *>("loftDialog");require(panel,"dialogo loft presente");
        auto *label=panel->findChild<QPlainTextEdit *>("functionPreviewMessage");
        auto *sections=panel->findChild<QListWidget *>("loftSections");
        require(!view.preview_.valid && view.preview_.key.isEmpty() && label->toPlainText().contains(QStringLiteral("almeno due")),"una sezione non mostra calcolo inesistente");
        auto *guides = panel->findChild<QListWidget *>("loftGuides");
        require(sections && guides && !sections->count() && !guides->count() && view.referencePicking()
                && sections->property("functionPickActive").toBool(), "Loft parte da sezioni e liste vuote");
        const auto selectSketch = [&](int sketch) {
            const auto refs = view.storyboardReferences(SceneObjectKind::Sketch, sketch);
            require(!refs.isEmpty() && view.pickStoryboardReference(refs.first()).isEmpty(), "schizzo scelto in storyboard");
        };
        panel->findChild<QPushButton *>("loftPickGuides")->click();
        selectSketch(0);
        require(guides->count()==1 && guides->property("functionPickActive").toBool()
                && !sections->property("functionPickActive").toBool(), "selettore delle guide evidenziato");
        panel->findChild<QPushButton *>("loftRemoveGuide")->click();
        require(!guides->count(), "guida rimossa dalla lista");
        panel->findChild<QPushButton *>("loftPickSections")->click();
        selectSketch(0);
        require(sections->count()==1 && !view.preview_.valid, "prima sezione senza anteprima");
        selectSketch(1);
        require(sections->count()==2 && !sections->item(0)->flags().testFlag(Qt::ItemIsUserCheckable),
                "due sezioni in ordine di selezione e senza spunte");
        QObject::connect(&poll,&QTimer::timeout,panel,[&,panel,label,sections] {
            if(!view.preview_.valid)return;
            poll.stop();
            panel->findChild<QPushButton *>("loftRemoveSection")->click();
            require(sections->count()==1, "rimuovi elimina la sezione dalla lista");
            require(!view.preview_.valid && view.preview_.key.isEmpty() && label->toPlainText().contains(QStringLiteral("almeno due")),"loft pronta torna in attesa quando manca una sezione");
            checked=true;panel->reject();
        });poll.start();
    });
    loftDialog(&owner,&view,QStringLiteral("Loft"),-1,loft,[](const auto &){return QString();});poll.stop();
    require(checked,"regressione loft completata");
    for(int mode:{3,4})for(bool copy:{false,true})for(bool multiple:{false,true}) {
        ExtrusionObject map;map.feature=BodyFeature::SurfaceTools;map.firstBody=0;map.surfaceTool.mode=mode;map.surfaceTool.mappingCopy=copy;
        if(multiple)for(int i:{0,1}){GeometryRef ref;ref.kind=11;ref.index=i;map.surfaceTool.sources.append(ref);}
        view.requestPreview(map,-1);
        require(view.preview_.replaced==ForgeCad::hiddenOperands(map),"mapping anteprima e risultato conservano le stesse sorgenti");
        view.clearPreview();
    }

    // Un rettangolo è composto da quattro entità. Il lato sotto il mouse
    // determina lo schizzo, anche dopo aver riarmato la scelta.
    DocumentState rectangle;
    rectangle.sketches = {doc.sketches.first()};
    {
        GeometryRef side;
        side.kind = 7; side.index = 0; side.element.kind = GeometryRef::Chain;
        side.sketchChain = {{0, 0, -1}, {0, 1, -1}};
        auto chain = loft;
        chain.loftSurface = true;
        chain.loftSections = {side, side};
        chain.loftSections[1].index = 1;
        DocumentState state, loaded;
        state.sketches = doc.sketches;
        state.extrusions = {chain};
        QByteArray data;
        require(ForgeCad::encodeDocument(state, data, false).isEmpty() && ForgeCad::decodeDocument(data, loaded).isEmpty()
                && loaded.extrusions[0].loftSections[1].sketchChain == side.sketchChain, "codec della sezione composta");
        auto sections = ForgeCad::resolveLoftSections(loaded.extrusions[0], 0, loaded.sketches, {});
        require(sections.size()==2 && sections[0].loop.segments.size()==2, "profilo limitato alla catena");
        const auto key = CadViewport::previewKey(chain, -1);
        chain.loftSections[0].sketchChain[1].element = 3;
        require(key != CadViewport::previewKey(chain, -1), "la cache distingue i tratti della sezione");
        chain.loftSections[0].remapChain({0, 1, 2, -1}, {});
        bool rejected = false;
        try { ForgeCad::resolveLoftSections(chain, 0, state.sketches, {}); }
        catch (const std::exception &) { rejected = true; }
        require(rejected, "la rimozione di un tratto non estende la sezione al profilo intero");
    }
    view.loadDocument(rectangle);
    view.resize(900, 600);
    view.setViewNormal(0);
    view.fitAll();
    QTimer::singleShot(0, &owner, [&] {
        auto *panel = owner.findChild<QDialog *>("loftDialog");
        auto *scope = panel->findChild<QComboBox *>("loftSectionScope");
        auto *sections = panel->findChild<QListWidget *>("loftSections");
        require(scope && scope->currentIndex() == 0, "Loft parte con lo schizzo intero");
        const auto click = [&](QPointF local, int kind) {
            const QPoint pixel = view.projectWorldPoint(ForgeCad::sketchToDisplay(local, view.sketches_.first())).toPoint();
            view.updateHover(pixel);
            require(view.refHoverValid_ && view.refHover_.kind == 7 && view.refHover_.element.kind == kind,
                    "evidenziazione coerente con intero o tratto");
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent event(type, pixel, view.mapToGlobal(pixel), Qt::LeftButton,
                                  type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(&view, &event);
            }
        };
        click({4,1}, -1);
        require(sections->count() == 1 && sections->item(0)->data(Qt::UserRole).toInt() == 0,
                "il clic su un lato seleziona il rettangolo intero");
        click({2,2}, -1);
        require(!sections->count(), "il secondo clic su un altro lato toglie il medesimo contorno");
        scope->setCurrentIndex(1);
        click({4,1}, 0);
        require(sections->count() == 1 && sections->item(0)->data(Qt::UserRole).toInt() == -1,
                "il singolo tratto resta selezionabile");
        panel->findChild<QPushButton *>("loftRemoveSection")->click();
        scope->setCurrentIndex(2);
        auto *add = panel->findChild<QPushButton *>("loftAddSectionChain");
        auto *clear = panel->findChild<QPushButton *>("loftResetSectionChain");
        require(add && clear && !add->isEnabled(), "sezione composta attende i tratti");
        click({4,1}, 0);
        require(!add->isEnabled() && !sections->count(), "primo tratto in attesa");
        click({2,1}, 0);
        add->click();
        require(!sections->count() && clear->isEnabled(), "due lati disgiunti non costituiscono una sezione");
        click({2,1}, 0);
        click({3,2}, 0);
        add->click();
        require(sections->count() == 1 && sections->item(0)->text().contains("2 tratti") && !add->isEnabled(),
                "due lati consecutivi costituiscono una sola sezione");
        click({3,2}, 0);
        click({4,1}, 0);
        add->click();
        require(sections->count() == 1, "nessun duplicato con selezione inversa");
        click({2,1}, 0);
        click({3,0}, 0);
        add->click();
        require(sections->count() == 2, "due catene distinte dello stesso schizzo");
        panel->findChild<QPushButton *>("loftRemoveSection")->click();
        panel->findChild<QPushButton *>("loftRemoveSection")->click();
        click({3,0}, 0);
        clear->click();
        require(!clear->isEnabled() && !sections->count(), "azzera solo la catena provvisoria");
        scope->setCurrentIndex(0);
        panel->findChild<QPushButton *>("loftPickGuides")->click();
        click({4,1}, 0);
        require(!sections->count() && panel->findChild<QListWidget *>("loftGuides")->count() == 1,
                "il selettore delle sezioni non estende le guide");
        panel->reject();
    });
    loftDialog(&owner, &view, QStringLiteral("Loft"), -1, loft, [](const auto &) { return QString(); });
}

static void functionPanelsLifecycleReview() {
 const auto check = [](bool value, const char *name) { require(value, name); };
 QMainWindow a,b;auto *va=new CadViewport(&a);a.setCentralWidget(va);auto *vb=new CadViewport(&b);b.setCentralWidget(vb);
 DocumentState doc;ExtrusionObject box;box.feature=BodyFeature::Primitive;box.name="Box";doc.extrusions.append(box);va->loadDocument(doc);vb->loadDocument(doc);
 {
 FunctionDialogPanel panel(&a,false);panel.setObjectName("loftDialog");auto *form=panel.createScrollableForm();ExtrusionObject loft;SurfaceEndControls controls(panel,*form,va,-1,loft);
 auto *mode=panel.findChild<QComboBox*>("surfaceStartContinuity");auto *pick=panel.findChild<QPushButton*>("surfaceStartFacesPick");
 mode->setCurrentIndex(3);pick->click();check(va->referencePicking(),"G1 faces picking");mode->setCurrentIndex(0);check(!va->referencePicking()&&!pick->isEnabled()&&!pick->isChecked(),"G0 cancels and unchecks picker");
 mode->setCurrentIndex(4);pick->click();check(va->referencePicking(),"plane picking");mode->setCurrentIndex(3);check(!va->referencePicking()&&!pick->isChecked(),"plane to faces cancels stale role");pick->click();check(va->referencePicking(),"new face picker can start");controls.stop();
 }
 {
 FunctionDialogPanel panel(&a,false);GeometryReferenceList list(panel,va,"multiple");list.setSelectionMode(QAbstractItemView::ExtendedSelection);
 GeometryRef x;x.kind=5;x.index=0;x.point.subshape=0;GeometryRef y=x;y.point.subshape=1;GeometryRef z=x;z.point.subshape=2;
 list.setReferences({x,y,z});list.setCurrentRow(1);list.item(0)->setSelected(true);list.setReferences({x,y,z});check(list.selectedItems().size()==2&&list.currentRow()==1,"multiselection refresh");
 list.setReferences({z,x,y});check(list.selectedItems().size()==2&&list.item(1)->isSelected()&&list.item(2)->isSelected()&&list.currentRow()==2,"selection follows reordered identities");
 list.setCurrentRow(0,QItemSelectionModel::NoUpdate);list.setReferences({y,z,x});check(list.currentRow()==1&&!list.currentItem()->isSelected()&&list.selectedItems().size()==2,"current stays separate from selection");
 list.setReferences({z,x});check(list.currentRow()==0&&list.selectedItems().size()==1&&list.item(1)->isSelected(),"removed references are discarded");
 x.point.x=37;list.setReferences({z,x});check(list.selectedItems().size()==1&&list.item(1)->isSelected(),"same face identity survives changed pick point");
 }
 {
 ExtrusionObject fill;fill.feature=BodyFeature::Pattern;fill.firstBody=0;
 QTimer::singleShot(0,&a,[&]{auto *pick=a.findChild<QPushButton*>("fillPatternBoundaryPick");check(bool(pick),"fill picker exists");if(!pick)return;pick->click();check(va->referencePicking(),"fill boundary picking");for(auto *d:a.findChildren<QDialog*>())if(d->findChild<QPushButton*>("fillPatternBoundaryPick"))d->reject();});
 check(!fillPatternDialog(&a,va,"Fill",-1,fill,[](const auto&){return QString();}),"fill cancel result");check(!va->referencePicking()&&!va->interactionLocked(),"fill cancel clears picker and lock");
 }
 for (int mode : {0,3}) {
 ExtrusionObject mapping;mapping.feature=BodyFeature::SurfaceTools;mapping.firstBody=0;mapping.surfaceTool.mode=mode;
 QTimer::singleShot(0,&a,[&]{auto *pick=a.findChild<QPushButton*>(mode==3?"mappingFacePick":"mappingSourceFacePick");check(bool(pick),"mapping picker exists");if(!pick)return;pick->click();check(va->referencePicking(),"mapping face picking");for(auto *d:a.findChildren<QDialog*>())if(d->findChild<QPushButton*>(mode==3?"mappingFacePick":"mappingSourceFacePick")) {QObject::connect(d,&QDialog::finished,d,[&]{check(!va->referencePicking(),"mapping picker cleared synchronously at finished");});d->reject();}});
 check(!surfaceMappingDialog(&a,va,"Mapping",-1,mapping,[](const auto&){return QString();}),"mapping cancel result");check(!va->referencePicking()&&!va->interactionLocked(),"mapping cancel clears picker and lock");
 }
 {
 FunctionDialogPanel pa(&a,false);bool rejected=false;
 QTimer::singleShot(0,&a,[&]{
 FunctionDialogPanel pb(&b,false);auto *form=pb.createScrollableForm();PreviewScope preview(vb,pb,form,-1);preview.request(box);vb->beginReferencePick(ForgeCad::DatumRoleFace,-1);vb->setReferencePickCallback([](bool,GeometryRef){});
 check(!runModeless(&b,vb,pb),"cross workspace runner rejected");rejected=true;check(!vb->referencePicking()&&!vb->interactionLocked()&&!vb->previewPending()&&pb.isHidden(),"second runner leaves no picker lock or panel");check(va->interactionLocked()&&!pa.isHidden(),"first runner remains active");check(!b.statusBar()->currentMessage().isEmpty(),"second workspace explains restriction");pa.reject();
 });
 check(!runModeless(&a,va,pa)&&rejected&&!va->interactionLocked(),"first runner closes and unlocks immediately");
 FunctionDialogPanel pb(&b,false);QTimer::singleShot(0,&pb,&QDialog::reject);check(!runModeless(&b,vb,pb)&&!vb->interactionLocked(),"second workspace opens after first closes");
 }
 {
 ForgeCad::DocumentTabsWindow host;auto *da=new QMainWindow;auto *db=new QMainWindow;
 da->setProperty("documentWorkspace",true);db->setProperty("documentWorkspace",true);
 auto *vda=new CadViewport(da);auto *vdb=new CadViewport(db);da->setCentralWidget(vda);db->setCentralWidget(vdb);
 host.addDocument(da,false);host.addDocument(db,false);host.activateDocument(da);FunctionDialogPanel pa(da,false);
 QTimer::singleShot(0,&host,[&]{host.activateDocument(db);FunctionDialogPanel pb(db,false);check(!runModeless(db,vdb,pb),"real tabs second runner rejected");host.activateDocument(da);pa.reject();});
 check(!runModeless(da,vda,pa)&&!vda->interactionLocked(),"real tabs original runner unlocked");
 }
 {
 FunctionDialogPanel pa(&a,false);
 QTimer::singleShot(0,&a,[&]{FunctionDialogPanel nested(&a,false);QTimer::singleShot(0,&nested,&QDialog::reject);check(!runModeless(&a,va,nested)&&va->interactionLocked(),"same workspace nesting preserves outer lock");pa.reject();});
 check(!runModeless(&a,va,pa)&&!va->interactionLocked(),"same workspace nested runner restores lock");
 }
}

static void functionPanelConfirmationReview() {
    PdfWindow window;
    window.resize(1360, 900);
    window.show();
    QApplication::processEvents();
    auto *view = window.findChild<CadViewport *>();
    auto *ribbon = window.findChild<QWidget *>(QStringLiteral("experimentalRibbon"));
    auto *ribbonOk = ribbon ? ribbon->findChild<QToolButton *>(QStringLiteral("ribbonFinishContext")) : nullptr;
    if (ribbon && !ribbonOk) ribbonOk = ribbon->findChild<QToolButton *>(QStringLiteral("ribbonDensity"));
    auto *ribbonCancel = ribbon ? ribbon->findChild<QToolButton *>(QStringLiteral("ribbonCancelFunction")) : nullptr;
    require(view && ribbonOk && ribbonCancel, "pannello, ribbon e viewport di produzione");

    DocumentState document;
    for (double z : {0., 5.}) {
        SketchObject profile;
        profile.name = QStringLiteral("Profilo");
        profile.customFrame = true;
        profile.frame.origin[2] = z;
        profile.segments = {{{2, 2}, {4, 2}}, {{4, 2}, {4, 4}}, {{4, 4}, {2, 4}}, {{2, 4}, {2, 2}}};
        document.sketches.append(profile);
    }
    for (int scenario : {0, 1, 2}) {
        const bool loft = scenario == 1;
        const bool cancel = scenario == 2;
        view->loadDocument(document);
        ExtrusionObject definition;
        definition.feature = loft ? BodyFeature::Loft : BodyFeature::Extrusion;
        definition.sketchIndex = loft ? -1 : 0;
        definition.loftSketches = loft ? QVector<int>{0, 1} : QVector<int>{};
        definition.distance = 4;
        QPointer<QDialog> panel;
        QPushButton *ok = nullptr;
        ForgeCad::ForgeBody ready;
        std::exception_ptr failure;
        int applies = 0, finished = 0;
        bool checked = false;
        const auto commit = [&](const ExtrusionObject &current) -> QString {
            ++applies;
            require(panel && panel->isHidden() && panel->property("functionApplying").toBool()
                        && view->interactionLocked() && ok->isEnabled()
                        && ribbonOk->text() == QStringLiteral("In corso…")
                        && !ribbonOk->isEnabled() && !ribbonCancel->isEnabled(),
                    "la conferma conserva il contesto ma impedisce un secondo comando");
            require(view->preview_.geometry == ready && view->preview_.valid,
                    "la chiusura temporanea conserva la geometria pronta");
            if (applies == 1) {
                ok->click();
                require(applies == 1, "Conferma non rientra mentre applica");
                return QStringLiteral("Verifica del recupero dopo errore");
            }
            return loft ? view->createBody(current) : view->createExtrusion(current, QStringLiteral("Estrusione"));
        };
        QTimer poll;
        poll.setInterval(10);
        QObject::connect(&poll, &QTimer::timeout, &window, [&] {
            auto *buttons = window.findChild<QDialogButtonBox *>(QStringLiteral("functionCommitButtons"));
            if (!buttons || !view->preview_.valid) return;
            poll.stop();
            for (auto *parent = buttons->parentWidget(); parent && !panel; parent = parent->parentWidget())
                panel = qobject_cast<QDialog *>(parent);
            try {
                require(panel && panel->isVisible(), "pannello di lavorazione reale aperto");
                ok = buttons->button(QDialogButtonBox::Ok);
                auto *error = panel->findChild<QPlainTextEdit *>(QStringLiteral("functionApplyError"));
                auto *preview = panel->findChild<QPlainTextEdit *>(QStringLiteral("functionPreviewMessage"));
                auto *scroll = panel->findChild<QScrollArea *>();
                require(ok && ok->text() == QStringLiteral("Conferma") && error && preview && scroll
                            && !scroll->isAncestorOf(error) && !scroll->isAncestorOf(preview)
                            && !scroll->isAncestorOf(buttons) && preview->toPlainText().contains(QStringLiteral("pronta")),
                        "stato anteprima, errore e azioni nel footer fisso");
                QObject::connect(panel, &QDialog::finished, panel, [&](int) { ++finished; });
                ready = view->preview_.geometry;
                if (cancel) {
                    ribbonCancel->click();
                } else {
                    if (loft) ok->click();
                    else ribbonOk->click();
                    require(panel->isVisible() && applies == 1 && finished == 0 && error->isVisible()
                                && error->toPlainText().contains(QStringLiteral("recupero dopo errore"))
                                && ribbonOk->text() == QStringLiteral("Conferma") && ribbonOk->isEnabled()
                                && view->extrusions().isEmpty(),
                            "un errore riapre gli stessi controlli e restituisce il comando al ribbon");
                    if (loft) ribbonOk->click();
                    else ok->click();
                }
                checked = true;
            } catch (...) {
                failure = std::current_exception();
                if (panel) panel->reject();
            }
        });
        QTimer watchdog;
        watchdog.setSingleShot(true);
        QObject::connect(&watchdog, &QTimer::timeout, &window, [&] {
            for (auto *opened : window.findChildren<QDialog *>()) if (opened->isVisible()) opened->reject();
        });
        watchdog.start(8000);
        poll.start();
        const bool accepted = loft ? loftDialog(&window, view, QStringLiteral("Loft"), -1, definition, commit)
                                   : extrusionDialog(&window, view, QStringLiteral("Estrusione"), -1, definition, commit);
        if (failure) std::rethrow_exception(failure);
        require(checked && accepted == !cancel && finished == 1 && applies == (cancel ? 0 : 2)
                    && !view->interactionLocked() && !view->preview_.valid && view->preview_.key.isEmpty(),
                "chiusura definitiva sblocca il documento e pulisce l'anteprima");
        if (cancel) {
            require(view->extrusions().isEmpty(), "Annulla dal ribbon conserva la geometria");
        } else {
            require(view->extrusions().size() == 1 && view->extrusions().front().forgeBody == ready,
                    "pannello e ribbon confermano la geometria già calcolata");
            view->undo();
            require(view->extrusions().isEmpty(), "una sola voce Undo per la conferma riuscita");
        }
    }
    std::cout << "PASS workflow pannelli: footer, ribbon, errore, retry, annullamento e Undo\n";
}

static void previewPickerContextReview() {
    QMainWindow owner; CadViewport view;
    DocumentState state; SketchObject boundary;
    boundary.segments={{{0,0},{20,0}},{{20,0},{20,12}},{{20,12},{0,12}},{{0,12},{0,0}}};state.sketches={boundary};
    ExtrusionObject seed;seed.feature=BodyFeature::Primitive;seed.primitive.origin[0]=-50;state.extrusions={seed};view.loadDocument(state);
    const auto original=view.extrusions()[0].forgeBody;
    GeometryRef contour;contour.kind=7;contour.index=0;ExtrusionObject fill;fill.feature=BodyFeature::Pattern;fill.firstBody=0;
    fill.pattern.kind=3;fill.pattern.refs={contour};fill.pattern.spacing=4;fill.pattern.spacing2=4;
    QTimer poll;poll.setInterval(20);QElapsedTimer elapsed;elapsed.start();bool checked=false;
    QObject::connect(&poll,&QTimer::timeout,&owner,[&] {
        auto *source=owner.findChild<QComboBox*>("fillPatternSource");if(!source)return;
        QDialog *panel=nullptr;for(auto *d:owner.findChildren<QDialog*>())if(d->findChild<QComboBox*>("fillPatternSource"))panel=d;
        if(!view.preview_.valid){if(elapsed.elapsed()>15000){poll.stop();panel->reject();}return;}
        poll.stop();require(!view.isBodyVisibleInScene(0),"anteprima pronta sostituisce sorgente");
        const auto geometry=view.preview_.geometry;const auto key=view.preview_.key;
        QPushButton *pick=nullptr;for(auto *b:source->parentWidget()->findChildren<QPushButton*>())if(b->text()==QStringLiteral("Dalla vista"))pick=b;
        require(pick,"picker sorgente presente");pick->click();
        require(view.referencePicking()&&view.refPickOwner_==-1&&view.isBodyVisibleInScene(0),"creazione mostra input selezionabile durante picker");
        GeometryRef hit;require(view.pickReference(view.projectWorldPoint(QVector3D(-49.5,.5,.5)).toPoint(),hit)&&hit.index==0,"raggio sceglie sorgente visibile");
        require(view.preview_.valid&&view.preview_.geometry==geometry&&view.preview_.key==key,"picker conserva anteprima pronta");
        pick->click();require(!view.referencePicking()&&!view.isBodyVisibleInScene(0),"uscita picker ripristina anteprima");
        auto *edges=panel->findChild<QPushButton*>("fillPatternBoundaryPick");edges->click();
        require(view.referencePicking()&&view.isBodyVisibleInScene(0),"picker contorni mostra scena input");
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escape);
        require(!view.referencePicking(),"Esc termina picker contorni");checked=true;panel->reject();
    });poll.start();fillPatternDialog(&owner,&view,"Fill picker",-1,fill,[](const auto&){return QString();});poll.stop();
    require(checked&&!view.referencePicking()&&!view.interactionLocked()&&view.preview_.key.isEmpty(),"annulla ripulisce picker e anteprima");
    require(view.extrusions().size()==1&&view.extrusions()[0].forgeBody==original&&view.isBodyVisibleInScene(0),"annulla conserva modello e visibilita'");
    // La storia futura rimane esclusa anche con una lista di candidati esplicita.
    DocumentState history;history.extrusions={seed,seed};view.loadDocument(history);view.setHistoryPosition(1);
    view.setPickBodies({0,1});view.beginReferencePick(ForgeCad::DatumRoleFace,-1);
    require(view.isBodyVisibleInScene(0)&&!view.isBodyVisibleInScene(1),"rollback non mostra candidati futuri");view.cancelReferencePick();view.setPickBodies({});
    view.setHistoryPosition(2);view.beginReferencePick(ForgeCad::DatumRoleFace,1);
    require(view.isBodyVisibleInScene(0)&&!view.isBodyVisibleInScene(1),"modifica usa scena precedente alla feature");view.cancelReferencePick();
    view.extrusions_[0].visible=false;view.setPickBodies({0});view.beginReferencePick(ForgeCad::DatumRoleFace,-1);
    require(view.referenceBodyEligible(0)&&view.isBodyVisibleInScene(0),"operando consumato esplicito resta visibile e selezionabile");view.cancelReferencePick();view.setPickBodies({});
    ExtrusionObject curve;curve.feature=BodyFeature::Helix;
    auto line=std::make_shared<ForgeCad::Kernel::Line<3>>(ForgeCad::Kernel::Vec3(),ForgeCad::Kernel::Vec3(0,0,1));
    curve.curve=std::make_shared<ForgeCad::Kernel::TrimmedCurve<3>>(line,0,3);view.extrusions_.append(curve);view.setHistoryPosition(3);
    view.beginReferencePick(ForgeCad::DatumRolePoint,-1);require(view.isBodyDrawn(2)&&view.isBodyVisibleInScene(2),"curva 3D visibile durante scelta punto");view.cancelReferencePick();
}

static void mappingLinkedPickerReview() {
    QMainWindow owner;CadViewport view;DocumentState state;ExtrusionObject box;box.feature=BodyFeature::Primitive;box.primitive.size[0]=4;box.primitive.size[1]=2;state.extrusions={box};view.loadDocument(state);
    const auto body=view.extrusions()[0].forgeBody;const auto face=body->faces()[0];ForgeCad::Kernel::Vec3 point;ForgeCad::Kernel::Vec2 anchor;
    require(ForgeCad::Kernel::faceInteriorPoint(*body,face,point,&anchor),"punto faccia per mappa");GeometryRef ref;ref.kind=5;ref.index=0;ref.point.subshape=face.index;ref.point.geometry=int(body->face(face).surface->type());ref.point.x=point.x();ref.point.y=point.y();ref.point.z=point.z();GeometryRef plane;plane.kind=1;plane.index=0;
    ExtrusionObject flat;flat.feature=BodyFeature::SurfaceTools;flat.firstBody=0;flat.surfaceTool.mode=3;flat.surfaceTool.mappingQuilt=true;flat.surfaceTool.targets={ref,plane};flat.surfaceTool.sources={ref};flat.surfaceTool.mappingU=anchor.x();flat.surfaceTool.mappingV=anchor.y();
    require(view.createBody(flat).isEmpty()&&view.createBody(box).isEmpty(),"mappa associata reale e sorgente wrap");
    ExtrusionObject wrap;wrap.feature=BodyFeature::SurfaceTools;wrap.firstBody=2;wrap.surfaceTool.mode=4;wrap.surfaceTool.mappingQuilt=true;wrap.surfaceTool.targets={ref,plane};
    for(bool source:{false,true}) {
        int applied=0;bool checked=false;QTimer::singleShot(0,&owner,[&] {
            auto *target=owner.findChild<QPushButton*>("mappingFacePick");auto *pick=owner.findChild<QPushButton*>(source?"mappingSourceFacePick":"mappingFacePick");auto *planes=owner.findChild<QComboBox*>("mappingPlane");
            QDialog *panel=nullptr;for(auto *d:owner.findChildren<QDialog*>())if(d->findChild<QComboBox*>("mappingPlane"))panel=d;
            require(target&&pick&&planes&&panel,"controlli mapping presenti");pick->click();require(view.referencePicking(),"picker mapping avviato");
            int linked=-1;for(int i=0;i<planes->count();++i)if(planes->itemText(i).startsWith(QStringLiteral("Mappa di")))linked=i;
            require(linked>=0,"mappa associata disponibile");planes->setCurrentIndex(linked);
            require(!target->isEnabled()&&view.referencePicking()==source,"collegamento termina solo selezione destinazione");
            if(source){require(pick->isEnabled(),"sorgente ancora applicabile");QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escape);require(!view.referencePicking(),"Esc termina sorgente conservata");panel->reject();}
            else panel->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            checked=true;
        });
        surfaceMappingDialog(&owner,&view,"Mapping linked",-1,wrap,[&](const auto&){++applied;return QString();});
        require(checked&&applied==(source?0:1),"mapping collegato confermabile senza picker obsoleto");
        require(!view.referencePicking()&&!view.interactionLocked()&&view.preview_.key.isEmpty()&&view.extrusions().size()==3,"mapping ripulisce stato senza mutare modello");
    }
}

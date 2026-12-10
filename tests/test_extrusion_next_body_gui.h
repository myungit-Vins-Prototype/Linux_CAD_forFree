// Incluso nel friend ViewportInteractionTest.
static void extrusionNextBodyGuiRegressions(bool openGl) {
    using namespace ForgeCad;
    const auto profile = [] {
        SketchObject sketch;
        sketch.name = QStringLiteral("Profilo fra i corpi");
        sketch.segments = {{{0, 0}, {2, 0}}, {{2, 0}, {2, 2}}, {{2, 2}, {0, 2}}, {{0, 2}, {0, 0}}};
        return sketch;
    };
    const auto target = [](double z, const QString &name) {
        ExtrusionObject body; body.feature = BodyFeature::Primitive; body.name = name;
        body.primitive.origin[0] = body.primitive.origin[1] = -1;
        body.primitive.origin[2] = z;
        body.primitive.size[0] = body.primitive.size[1] = 4;
        body.primitive.size[2] = 2;
        return body;
    };
    const auto zBounds = [](const ForgeBody &body) {
        require(bool(body), "B-rep disponibile per controllare il limite prossimo corpo");
        double low = 1e100, high = -1e100;
        for (auto vertex : body->vertices()) {
            const double z = body->vertex(vertex).point.z();
            low = std::min(low, z); high = std::max(high, z);
        }
        return QPair<double, double>{low, high};
    };
    QMainWindow window;
    auto *view = new CadViewport(&window);
    window.setCentralWidget(view);
    view->tessellationQuality_ = 0;
    DocumentState state;
    state.sketches = {profile()};
    state.extrusions = {target(4, QStringLiteral("Limite positivo")), target(-7, QStringLiteral("Limite invertito"))};
    view->loadDocument(state);
    if (openGl) {
        require(QGuiApplication::platformName() != QStringLiteral("offscreen"), "QA estrusione GL richiede una sessione grafica");
        window.resize(1100, 800); window.show();
        view->setReferencePlanesVisible(false); view->setAxesVisible(false); view->setGridVisible(false);
        view->setViewPreset(4); view->fitAll(); QApplication::processEvents();
    }
    const auto findPanel = [&]() -> QDialog * {
        for (auto *dialog : window.findChildren<QDialog *>())
            if (dialog->findChild<QComboBox *>(QStringLiteral("extrusionExtent"))) return dialog;
        return nullptr;
    };
    const auto waitPreview = [&] {
        QElapsedTimer wait; wait.start();
        while ((view->previewPending() || view->previewRunning_ || (view->previewTimer_ && view->previewTimer_->isActive()))
               && wait.elapsed() < 15000) QApplication::processEvents();
        require(view->preview_.valid && !view->previewRunning_, qPrintable(QStringLiteral("anteprima prossimo corpo: ") + view->previewError()));
    };
    ExtrusionObject definition; definition.sketchIndex = 0; definition.distance = 2;
    definition.extrudeSides = 2; definition.distance2 = 1; definition.extrudeSurface = true;
    bool inspected = false, applied = false;
    ForgeBody nextBodyPreview;
    std::exception_ptr failure;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = findPanel();
        try {
            require(dialog, "pannello estrusione aperto");
            auto *extent = dialog->findChild<QComboBox *>(QStringLiteral("extrusionExtent"));
            auto *direction = dialog->findChild<QComboBox *>(QStringLiteral("extrusionNextBodyDirection"));
            auto *sides = dialog->findChild<QComboBox *>(QStringLiteral("extrusionSides"));
            auto *surface = dialog->findChild<QCheckBox *>(QStringLiteral("extrusionSurface"));
            auto *distance = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("extrusionDistance"));
            auto *flip = dialog->findChild<QPushButton *>(QStringLiteral("extrusionReverse"));
            auto *reference = dialog->findChild<QPushButton *>(QStringLiteral("extrusionExtentReference"));
            require(extent && direction && sides && surface && distance && flip && reference && extent->count() == 5
                        && extent->itemText(0) == QStringLiteral("Distanza")
                        && extent->itemText(3) == QStringLiteral("Fino a una faccia o a un piano")
                        && extent->itemText(4) == QStringLiteral("Fino al prossimo corpo"),
                    "nuova fine appesa senza cambiare gli indici esistenti");
            extent->setCurrentIndex(4);
            for (int pass = 0; pass < 4; ++pass) QApplication::processEvents();
            auto *sidesModel = qobject_cast<QStandardItemModel *>(sides->model());
            auto *scroll = dialog->findChild<QScrollArea *>(QStringLiteral("functionDialogScroll"));
            require(direction->isVisibleTo(dialog) && !reference->isVisibleTo(dialog) && !distance->isVisibleTo(dialog)
                        && !view->referencePicking() && sides->currentIndex() == 0 && sidesModel
                        && !sidesModel->item(1)->isEnabled() && !sidesModel->item(2)->isEnabled()
                        && !surface->isChecked() && !surface->isEnabled(),
                    "prossimo corpo usa verso esplicito, nessun picker, un verso solido");
            if (openGl)
                require(scroll && scroll->viewport()->rect().contains(QRect(direction->mapTo(scroll->viewport(), QPoint()), direction->size())),
                        "direzione subito visibile anche nel pannello compatto");
            waitPreview();
            auto bounds = zBounds(view->preview_.geometry);
            require(std::abs(bounds.first) < 1e-7 && std::abs(bounds.second - 4) < 1e-7,
                    "anteprima positiva termina sul corpo superiore");
            direction->setCurrentIndex(1);
            extent->setCurrentIndex(0);
            require(flip->isChecked() && distance->value() == 2.0 && view->featureHandleValue() == -2.0,
                    "la distanza resta positiva e conserva il verso scelto per il prossimo corpo");
            extent->setCurrentIndex(4);
            require(direction->currentIndex() == 1, "il verso si conserva cambiando la fine dell'estrusione");
            waitPreview();
            bounds = zBounds(view->preview_.geometry);
            require(std::abs(bounds.first + 5) < 1e-7 && std::abs(bounds.second) < 1e-7,
                    "anteprima invertita termina sul corpo inferiore");
            if (openGl) {
                const auto directory = qEnvironmentVariable("FORGECAD_GUI_REVIEW_QA_DIR");
                const auto frame = view->grabFramebuffer();
                require(!frame.isNull(), "rendering della nuova estrusione in anteprima");
                if (!directory.isEmpty())
                    require(QDir().mkpath(directory) && frame.save(QDir(directory).filePath(QStringLiteral("next-body-preview.png")))
                                && dialog->grab().save(QDir(directory).filePath(QStringLiteral("next-body-dialog.png"))),
                            "catture anteprima e pannello prossimo corpo");
                view->makeCurrent(); require(view->glGetError() == GL_NO_ERROR, "anteprima prossimo corpo senza errori GL"); view->doneCurrent();
            }
            nextBodyPreview = view->preview_.geometry;
            inspected = true;
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            require(applied, "conferma della nuova modalita' raggiunge il callback senza riferimento");
        } catch (...) { failure = std::current_exception(); if (dialog) dialog->reject(); }
    });
    const bool accepted = extrusionDialog(&window, view, QStringLiteral("Prossimo corpo"), -1, definition,
        [&](const ExtrusionObject &d) {
            require(d.extent == 4 && d.distance < 0 && d.extentRef.kind < 0 && d.extrudeSides == 0 && !d.extrudeSurface,
                    "parametri GUI della nuova estrusione coerenti");
            const auto error = view->createExtrusion(d, QStringLiteral("Fino al prossimo corpo"));
            applied = error.isEmpty();
            return error;
        });
    if (failure) std::rethrow_exception(failure);
    require(accepted && inspected && applied && view->extrusions_.size() == 3 && view->preview_.key.isEmpty()
                && !view->refPickFinished_, "conferma pulisce anteprima e callback del pannello");
    const auto &nextBody = view->extrusions_.at(2);
    require(nextBody.forgeBody == nextBodyPreview && nextBody.featureId != 0
                && nextBody.booleanTools.size() == 2 && nextBody.booleanTools.contains(0) && nextBody.booleanTools.contains(1),
            "conferma fino al prossimo corpo riusa il B-rep e conserva l'elenco dei candidati");
    const auto created = Kernel::writeBodyBinary(*nextBody.forgeBody);
    view->undo(); require(view->extrusions_.size() == 2, "Undo unico della nuova estrusione");
    view->redo(); require(view->extrusions_.size() == 3 && view->extrusions_[2].extent == 4
                             && Kernel::writeBodyBinary(*view->extrusions_[2].forgeBody) == created,
                         "Redo conserva la nuova modalita' e la geometria esatta");
    // Il nome genealogico prevale sulla firma geometrica anche per le anteprime.
    const auto &limit = view->extrusions_.front();
    GeometryRef faceRef;
    faceRef.kind = 5;
    faceRef.index = 0;
    faceRef.featureId = limit.featureId;
    QString upperName;
    for (auto face : limit.forgeBody->faces()) {
        Kernel::Vec3 point;
        require(Kernel::faceInteriorPoint(*limit.forgeBody, face, point), "punto interno della faccia limite");
        if (std::abs(point.z() - 4) < 1e-7) faceRef.point = faceReference(*limit.forgeBody, face, point);
        if (std::abs(point.z() - 6) < 1e-7) upperName = faceReference(*limit.forgeBody, face, point).name;
    }
    require(!faceRef.point.name.isEmpty() && !upperName.isEmpty() && faceRef.point.name != upperName,
            "facce limite parallele con nomi distinti");
    ExtrusionObject toFace;
    toFace.sketchIndex = 0;
    toFace.extent = 3;
    toFace.extentRef = faceRef;
    view->requestPreview(toFace);
    waitPreview();
    require(std::abs(zBounds(view->preview_.geometry).second - 4) < 1e-7,
            "anteprima associativa sul primo piano");
    const ForgeBody firstPreview = view->preview_.geometry;
    toFace.extentRef.point.name = upperName;
    view->requestPreview(toFace);
    waitPreview();
    require(std::abs(zBounds(view->preview_.geometry).second - 6) < 1e-7,
            "il solo cambio di nome invalida il B-rep e raggiunge l'altra faccia");
    const ForgeBody upperPreview = view->preview_.geometry;
    toFace.extentRef.point.name = faceRef.point.name;
    view->requestPreview(toFace);
    require(view->preview_.valid && view->preview_.geometry == firstPreview,
            "il primo limite torna dalla cache delle anteprime");
    toFace.extentRef.point.name = upperName;
    view->requestPreview(toFace);
    require(view->preview_.valid && view->preview_.geometry == upperPreview,
            "il secondo limite torna dalla cache delle anteprime");
    clientOk(view->createExtrusion(toFace, QStringLiteral("Fino alla faccia nominata")));
    require(view->extrusions_.last().forgeBody == upperPreview,
            "creazione associativa pubblica il B-rep recuperato dalla cache");
    require(std::abs(zBounds(view->extrusions_.last().forgeBody).second - 6) < 1e-7,
            "la conferma calcola lo stesso limite della seconda anteprima");
    const int editedIndex = int(view->extrusions_.size()) - 1;
    auto edited = view->extrusions_.at(editedIndex);
    require(std::abs(edited.distance - 6) < 1e-7, "distanza iniziale risolta sul piano superiore");
    edited.extentRef.point.name = faceRef.point.name;
    edited.plane = 2;  // Copia legacy, il piano effettivo viene dallo schizzo.
    view->requestPreview(edited, editedIndex);
    waitPreview();
    require(std::abs(zBounds(view->preview_.geometry).second - 4) < 1e-7,
            "anteprima di modifica sulla faccia inferiore nominata");
    const ForgeBody editPreview = view->preview_.geometry;
    clientOk(view->updateBody(editedIndex, edited));
    const auto &updated = view->extrusions_.at(editedIndex);
    require(updated.forgeBody == editPreview && updated.plane == view->sketches_.at(0).plane
                && updated.featureId == edited.featureId,
            "la modifica associativa pubblica il B-rep dell'anteprima, il piano e l'identita'");
    require(std::abs(zBounds(updated.forgeBody).second - 4) < 1e-7,
            "la modifica conserva il limite geometrico dell'anteprima");
    require(std::abs(updated.distance - 4) < 1e-7,
            qPrintable(QStringLiteral("distanza risolta dopo modifica: %1, attesa 4").arg(updated.distance)));
    require(updated.extentRef.point.name == faceRef.point.name
                && std::any_of(updated.referenceResolutions.begin(), updated.referenceResolutions.end(),
                    [&](const TopologyReferenceResolution &resolution) {
                        return resolution.kind == 5 && resolution.reference.name == faceRef.point.name
                            && resolution.method == TopologyResolutionMethod::Name && resolution.sourceIndex == 0
                            && resolution.sourceFeatureId == faceRef.featureId;
                    }),
            "la modifica pubblica il nuovo riferimento per nome e il suo esito");
    auto movedLimit = view->extrusions_.front();
    movedLimit.primitive.origin[2] = 8.;
    view->requestPreview(toFace);
    waitPreview();
    const ForgeBody previousContext = view->preview_.geometry;
    clientOk(view->updateBody(0, movedLimit));
    require(view->preview_.key.isEmpty(), "lo spostamento del corpo limite invalida l'anteprima");
    // Conferma subito, prima che il timer dell'anteprima abbia avviato il worker.
    view->requestPreview(toFace);
    require(view->previewPending() && !view->previewRunning_, "anteprima associativa non ancora pronta");
    clientOk(view->createExtrusion(toFace, QStringLiteral("Limite spostato")));
    const auto &afterContextChange = view->extrusions_.last();
    require(afterContextChange.forgeBody != previousContext
                && std::abs(zBounds(afterContextChange.forgeBody).second - 10) < 1e-7
                && std::abs(afterContextChange.distance - 10) < 1e-7,
            "conferma anticipata ricalcola sul corpo limite spostato");
    view->loadDocument(state);
    clientOk(view->createScale(0, 1.1, 0, {}, QStringLiteral("Scala da sopprimere")));
    const int aliasIndex = int(view->extrusions_.size()) - 1;
    clientOk(view->setFeatureSuppressed(aliasIndex, true));
    const auto &original = view->extrusions_.at(0);
    const auto &alias = view->extrusions_.at(aliasIndex);
    require(alias.suppressed && alias.forgeBody == original.forgeBody && alias.featureId != original.featureId,
            "lo stadio soppresso condivide il B-rep del predecessore");
    auto throughAlias = toFace;
    throughAlias.extentRef.index = aliasIndex;
    throughAlias.extentRef.featureId = alias.featureId;
    ExtrusionObject direct = throughAlias;
    ForgeCad::buildBody(direct, int(view->extrusions_.size()), view->sketches_, view->extrusions_,
                        view->tessellationQuality_, false);
    require(direct.forgeBody && direct.referenceResolutions.size() == 1
                && direct.referenceResolutions.front().sourceIndex == 0
                && direct.referenceResolutions.front().sourceFeatureId == original.featureId,
            "l'audit della costruzione diretta identifica il primo stadio con lo stesso B-rep");
    const auto faceNames = [](const Kernel::Body &body) {
        QStringList names;
        for (auto face : body.faces()) {
            Kernel::Vec3 point;
            require(Kernel::faceInteriorPoint(body, face, point), "punto interno per il nome della faccia estrusa");
            const auto name = faceReference(body, face, point).name;
            require(!name.isEmpty(), "nome genealogico della faccia estrusa");
            names.append(name);
        }
        names.sort();
        return names;
    };
    const auto directNames = faceNames(*direct.forgeBody);
    view->requestPreview(throughAlias);
    waitPreview();
    const ForgeBody aliasPreview = view->preview_.geometry;
    clientOk(view->createExtrusion(throughAlias, QStringLiteral("Limite sullo stadio soppresso")));
    const auto &published = view->extrusions_.last();
    require(published.forgeBody == aliasPreview, "conferma associativa riusa anche l'anteprima tramite uno stadio soppresso");
    require(published.referenceResolutions.size() == 1
                && published.referenceResolutions.front().sourceIndex == direct.referenceResolutions.front().sourceIndex
                && published.referenceResolutions.front().sourceFeatureId == direct.referenceResolutions.front().sourceFeatureId
                && published.referenceResolutions.front().method == direct.referenceResolutions.front().method,
            "l'audit da anteprima coincide con la costruzione diretta quando gli stadi condividono il B-rep");
    require(faceNames(*published.forgeBody) == directNames,
            "i nomi genealogici delle facce coincidono con la costruzione diretta");
    // Nessun candidato: il messaggio viene dal calcolo, non da una richiesta
    // di scegliere un riferimento che questa modalita' non richiede.
    state.extrusions.clear(); view->loadDocument(state);
    definition.extent = 4; definition.extrudeSides = 0; definition.extrudeSurface = false;
    bool missingTargetSeen = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = findPanel();
        try {
            require(dialog && !view->referencePicking(), "nuova modalita' senza candidati apre senza picker");
            QElapsedTimer wait; wait.start();
            while ((view->previewPending() || view->previewRunning_) && wait.elapsed() < 15000) QApplication::processEvents();
            require(view->previewError().contains(QStringLiteral("corp"), Qt::CaseInsensitive),
                    "assenza di corpo limite segnalata chiaramente nell'anteprima");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            auto *message = dialog->findChild<QPlainTextEdit *>(QStringLiteral("functionApplyError"));
            missingTargetSeen = message && message->isVisibleTo(dialog)
                && message->toPlainText().contains(QStringLiteral("corp"), Qt::CaseInsensitive)
                && !message->toPlainText().contains(QStringLiteral("Scegli prima nella vista")) && view->extrusions_.isEmpty();
            require(missingTargetSeen, "nessun corpo valido produce errore chiaro e nessuna modifica");
            dialog->reject();
        } catch (...) { failure = std::current_exception(); if (dialog) dialog->reject(); }
    });
    require(!extrusionDialog(&window, view, QStringLiteral("Nessun corpo prossimo"), -1, definition,
                            [&](const ExtrusionObject &d) { return view->createExtrusion(d, QStringLiteral("Non creato")); }),
            "pannello senza corpo limite annullato");
    if (failure) std::rethrow_exception(failure);
    require(missingTargetSeen && view->extrusions_.isEmpty() && view->preview_.key.isEmpty(), "errore e Annulla lasciano intatto il documento");
    std::cout << "PASS estrusione prossimo corpo GUI: opzione, versi, anteprima, conferma, Undo/Redo ed errore senza limite" << std::endl;
}

static void sketchDimensionHistory() {
    using namespace ForgeCad;
    PdfWindow window;
    auto &view = *window.viewport_;
    const int index = view.createSketch(0, QStringLiteral("Quote"));
    require(index == 0, "nuovo schizzo per le quote");
    auto &sketch = view.sketches_[index];
    sketch.segments = {{{0, 0}, {4, 0}}, {{0, 2}, {4, 2}}};
    const ConstraintRef line{0, 0, -1}, other{0, 1, -1};
    sketch.geometricConstraints = {
        makeConstraint(sketch, ConstraintType::Fix, {{0, 0, 0}}),
        makeConstraint(sketch, ConstraintType::Horizontal, {line}),
        makeConstraint(sketch, ConstraintType::Horizontal, {other}),
        makeConstraint(sketch, ConstraintType::Distance, {line})
    };
    const auto errors = constraintErrors(sketch, {3, 0, 3, 2, -1, 4});
    require(errors.size() == 6 && errors[0] == constraintError(sketch, sketch.geometricConstraints[3])
            && errors[0] == errors[2] && errors[1] == 0 && errors[3] == 0
            && std::isinf(errors[4]) && std::isinf(errors[5]), "residui in ordine, duplicati e indici non validi");
    view.analysisDirty_ = true;
    view.history_.clear();
    view.selectionChanged();
    QApplication::processEvents();
    auto *list = window.findChild<QListWidget *>(QStringLiteral("sketchConstraintList"));
    require(list && list->count() == 4, "elenco dei vincoli iniziale");
    const QPersistentModelIndex row(list->model()->index(3, 0));
    const QPersistentModelIndex tree(window.modelTree_->model()->index(0, 0));
    require(tree.isValid(), "albero popolato prima della modifica");
    list->item(3)->setSelected(true);
    const auto verify = [&](double value) {
        const auto &current = view.sketches_.at(index);
        const auto &dimension = current.geometricConstraints.at(3);
        require(dimension.value == value && constraintError(current, dimension) < 1e-10,
                "valore e geometria ripristinati insieme");
        require(list->count() == 4 && list->item(3)->text() == QStringLiteral("4. ") + describeConstraint(current, dimension)
                && list->item(3)->data(Qt::UserRole).toInt() == 3, "riga quota sincronizzata");
    };
    for (double value : {6., 8.}) {
        require(view.setConstraintValue(3, value).isEmpty(), "modifica quota locale");
        QApplication::processEvents();
        verify(value);
        require(row.isValid() && list->item(3)->isSelected() && tree.isValid(),
                "righe, selezione e albero conservati durante la modifica");
    }
    require(view.hasPendingSketchChanges() && view.canUndo() && !view.canRedo(), "modifiche in attesa di rigenerazione");
    view.undo();
    verify(6.);
    view.undo();
    verify(4.);
    require(!view.canUndo() && !view.hasPendingSketchChanges(), "una voce Undo per ciascuna quota");
    view.redo();
    verify(6.);
    view.redo();
    verify(8.);
    require(!view.canRedo() && view.hasPendingSketchChanges(), "ripristino delle modifiche pendenti");
    view.undo();
    require(view.setConstraintValue(3, 5.).isEmpty() && !view.canRedo(), "nuova quota dopo Undo invalida Redo");
    verify(5.);

    // Il filtro cambia la corrispondenza fra righe visibili e indici.
    QCheckBox *filter = nullptr;
    for (auto *box : window.findChildren<QCheckBox *>())
        if (box->text() == QStringLiteral("Solo i vincoli delle entita' scelte")) filter = box;
    require(filter, "filtro dei vincoli");
    view.sketchSelections_ = {{0, 1}};
    view.selectionChanged();
    filter->setChecked(true);
    require(list->count() == 1 && list->item(0)->data(Qt::UserRole).toInt() == 2,
            "riga filtrata riferita al secondo segmento");
    view.sketches_[index].segments[1].second.setY(3);
    view.selectionChanged();
    require(list->item(0)->foreground().color() == QColor(255, 140, 90), "segnalazione del vincolo violato");
    view.sketches_[index].segments[1].second.setY(2);
    view.selectionChanged();
    require(list->item(0)->foreground().style() == Qt::NoBrush, "rimozione della segnalazione dopo la correzione");
    filter->setChecked(false);
    verify(5.);
    for (int i = 0; i < list->count(); ++i)
        require(list->item(i)->data(Qt::UserRole).toInt() == i, "indici originali dopo il filtro");

    auto link = std::make_shared<SketchLinkedReference>();
    link->entities = {other};
    link->sourceLabel = QStringLiteral("Bordo esterno");
    view.sketches_[index].linkedReferences = {link};
    view.selectionChanged();
    require(list->item(2)->text().contains(link->sourceLabel), "nome della sorgente nella riga riutilizzata");
    auto broken = std::make_shared<SketchLinkedReference>(*link);
    broken->error = QStringLiteral("Bordo assente");
    view.sketches_[index].linkedReferences = {broken};
    view.selectionChanged();
    require(list->item(2)->text().contains(QStringLiteral("ROTTO")) && list->item(2)->toolTip() == broken->error,
            "riferimento interrotto nella stessa riga");
    view.sketches_[index].linkedReferences.clear();
    view.selectionChanged();
    require(!list->item(2)->text().contains(link->sourceLabel) && list->item(2)->toolTip().isEmpty(),
            "ritorno a un vincolo locale");
}

static void sketchBuildDiagnostic() {
    sketchDimensionHistory();
    using namespace ForgeCad;
    CadViewport view;
    view.resize(700, 560);
    SketchObject sketch;
    sketch.segments = {{{0, 0}, {4, 0}}};
    const ConstraintRef line{0, 0, -1};
    const ConstraintRef endpoint{0, 0, 1};
    sketch.geometricConstraints = {
        makeConstraint(sketch, ConstraintType::Fix, {line}),
        makeConstraint(sketch, ConstraintType::Distance, {line})
    };
    view.sketches_ = {sketch};
    view.activeSketch_ = 0;
    view.sketchMode_ = true;
    view.setDrawingTool(DrawingTool::Dimension);

    const QString error = view.setConstraintValue(1, 8);
    require(!error.isEmpty() && view.buildDiagnosticError_ == error,
            "una quota impossibile produce diagnostica nella vista");
    require(view.sketches_.first().geometricConstraints.at(1).value == 4 && !view.history_.canUndo(),
            "quota e cronologia ripristinate dopo il rifiuto");
    require(view.buildDiagnostic_.paths == QVector<QVector<QVector3D>>{
                {view.mapSketchPoint(QPointF(0, 0), sketch), view.mapSketchPoint(QPointF(4, 0), sketch)}},
            "la diagnostica localizza il segmento a cui appartiene la quota");

    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape);
    require(view.buildDiagnosticError_.isEmpty() && view.sketchMode_,
            "Esc annulla lo strumento e pulisce la diagnostica");

    require(view.solveActiveDrag({{endpoint, QPointF(6, 0)}}, sketch)
            && view.sketches_.first().segments.first().second == QPointF(4, 0)
            && !view.history_.canUndo(), "drag impossibile conserva la posizione fissa");
    require(view.buildDiagnostic_.paths == QVector<QVector<QVector3D>>{{view.mapSketchPoint(QPointF(6, 0), sketch)}},
            "il drag fallito mostra la posizione richiesta");
    require(view.solveActiveDrag({{endpoint, QPointF(4, 0)}}, sketch) && view.buildDiagnosticError_.isEmpty(),
            "un drag compatibile cancella la diagnostica");

    SketchConstraint pierce;
    pierce.type = ConstraintType::Pierce;
    pierce.first = endpoint;
    view.sketches_.first().geometricConstraints.append(pierce);
    require(!view.solveActive({}, sketch) && view.buildDiagnostic_.context.contains(QStringLiteral("Pierce")),
            "un riferimento Pierce mancante e' segnalato come tale");
    require(view.buildDiagnostic_.paths == QVector<QVector<QVector3D>>{{view.mapSketchPoint(QPointF(4, 0), sketch)}},
            "la diagnostica Pierce localizza il punto del vincolo");
    require(view.sketches_.first().geometricConstraints.size() == 2, "rollback conserva soltanto i vincoli originali");
    view.endSketchMode();
    require(view.buildDiagnosticError_.isEmpty(), "uscire dallo schizzo rimuove la diagnostica");
    std::cout << "PASS sketch build diagnostic\n";
}

#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_operation_illustration.h"
#include "cad_drawing_browser.h"
#include "cad_drawing_window.h"
#include "cad_toolbar.h"
#include "cad_curve_extract.h"

#include "kernel/fk_cancel.h"
#include "cad_spatial_sketch.h"
#include "forgeCad2026_viewport.h"
#include "cuda_support.h"
#include "cad_cuda_tessellation.h"
#include "cad_constraints.h"
#include "cad_curve_solver.h"
#include "cad_document_io.h"
#include "cad_revision_client.h"
#include "cad_export.h"
#include "cad_expression.h"
#include "cad_datum.h"
#include "cad_features.h"
#include "cad_feature_dependencies.h"
#include "cad_feature_build.h"
#include "cad_import.h"
#include "cad_mass.h"
#include "cad_measure.h"
#include "cad_pattern.h"
#include "cad_assembly.h"
#include "cad_circular_pattern_fit.h"
#include "cad_pattern_variation_editor.h"
#include "forgeCad2026_storyboard.h"
#include "cad_extrude.h"
#include "cad_sketch_refs.h"
#include "cad_forge.h"
#include "cad_thread.h"
#include "cad_display_cache.h"
#include "cad_shape_analysis.h"
#include "fk_curve_ops.h"
#include "fk_draft.h"
#include "cad_overlay_renderer.h"
#include <QScrollArea>
#include <array>
#include <atomic>
#include <set>
#include "fk_classify.h"
#include "fk_history.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"
#include "fk_curve_algo.h"
#include "fk_topology.h"
#include "fk_micro.h"
#include "cad_history.h"
#include "cad_history_graph.h"
#include "cad_model_history.h"
#include "cad_topology_ref.h"
#include "cad_element_names.h"
#include "cad_icons.h"
#include "cad_kernel.h"
#include "cad_sketch_edit.h"
#include "cad_sketch_offset.h"
#include "cad_snap.h"
#include "fk_parallel.h"

#include "cad_menu.h"
#include "toolbar_editor.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include <thread>
#include <cstdio>
#include <limits>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

using ForgeCad::Gui::uiFont;
using ForgeCad::Gui::pointLength;
using ForgeCad::Gui::pointDistance;
using ForgeCad::Gui::kSelectionColor;
using ForgeCad::Gui::kHoverColor;
using ForgeCad::Gui::featureIconName;
using ForgeCad::Gui::wrappedNote;
using ForgeCad::Gui::runUntilApplied;



BlendDialogResult blendDialog(QWidget *parent, CadViewport *viewport, const QString &title, int base, int hidden,
                                     const QVector<EdgePoint> &edges, double size, bool chamfer, bool allowKindChange, const ChamferSpec &initialSpec,
                                     const std::function<QString(int, const QVector<EdgePoint> &, double, bool, const ChamferSpec &)> &apply,
                                     bool pickInView ) {
    if (!chamfer) return filletDialog(parent, viewport, title, base, hidden, edges, size, initialSpec, apply);
    BlendDialogResult result;
    int selectedBase = base;
    QVector<EdgePoint> selectedEdges = edges;
    bool previewStarted = !pickInView;
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(chamfer ? QStringLiteral("chamfer") : QStringLiteral("fillet"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *sizeBox = new ForgeCad::ExpressionSpinBox(&dialog);
    sizeBox->setDecimals(6);
    sizeBox->setRange(0.000001, 100000.0);
    sizeBox->setValue(size);
    QCheckBox *chamferBox = nullptr;
    auto *sizeLabel = new QLabel(&dialog);
    form->addRow(sizeLabel, sizeBox);
    if (allowKindChange) {
        chamferBox = new QCheckBox(QStringLiteral("Smusso (distanza) invece del raccordo (raggio)"), &dialog);
        chamferBox->setChecked(chamfer);
        form->addRow(QString(), chamferBox);
    }
    // Smusso: distanza uguale, due distanze o distanza e angolo; la prima distanza sulla
    // faccia di riferimento (normale piu' verso +Z, poi +X, poi +Y), o sull'altra con "Inverti".
    auto *modeBox = new QComboBox(&dialog);
    modeBox->addItems({QStringLiteral("Distanza uguale sulle due facce"), QStringLiteral("Due distanze"), QStringLiteral("Distanza e angolo")});
    modeBox->setCurrentIndex(qBound(0, initialSpec.mode, 2));
    auto *secondBox = new ForgeCad::ExpressionSpinBox(&dialog);
    secondBox->setDecimals(6);
    auto *secondLabel = new QLabel(&dialog);
    auto *flipBox = new QCheckBox(QStringLiteral("Inverti i lati (la prima distanza sull'altra faccia)"), &dialog);
    flipBox->setChecked(initialSpec.flip);
    flipBox->setToolTip(QStringLiteral("La prima distanza si misura sulla faccia con la normale piu' verso +Z (o +X, poi +Y):\n"
                                       "su uno spigolo in alto e' la faccia superiore, cioe' lungo X o Y; invertendo va sulla faccia laterale, lungo Z."));
    form->addRow(QStringLiteral("Smusso:"), modeBox);
    form->addRow(secondLabel, secondBox);
    form->addRow(QString(), flipBox);
    auto *propagateBox = new QCheckBox(QStringLiteral("Propaga lungo i bordi tangenti"), &dialog);
    propagateBox->setObjectName(QStringLiteral("chamferPropagate"));
    propagateBox->setChecked(initialSpec.fillet.propagate);
    form->addRow(QString(), propagateBox);
    auto *runoutBox = new QCheckBox(QStringLiteral("Chiusura tangente alle estremità"), &dialog);
    runoutBox->setObjectName(QStringLiteral("chamferTangentRunout"));
    runoutBox->setChecked(initialSpec.tangentRunout);
    runoutBox->setEnabled(!propagateBox->isChecked());
    runoutBox->setToolTip(QStringLiteral("Con la propagazione disattivata, riduce lo smusso a zero sui bordi tangenti adiacenti."));
    form->addRow(QString(), runoutBox);
    const auto currentChamfer = [chamferBox, chamfer] { return chamferBox ? chamferBox->isChecked() : chamfer; };
    double secondDistance = initialSpec.mode == 1 ? initialSpec.second : size, angle = initialSpec.mode == 2 ? initialSpec.second : 45.0;
    int shownMode = -1;
    const auto describe = [&] {
        const bool isChamfer = currentChamfer();
        const int mode = modeBox->currentIndex();
        sizeLabel->setText(!isChamfer ? QStringLiteral("Raggio del raccordo:")
                                      : mode == 0 ? QStringLiteral("Distanza dello smusso dallo spigolo:") : QStringLiteral("Prima distanza (faccia di riferimento):"));
        // La seconda misura: distanza o angolo (ognuna ricorda il suo valore).
        if (shownMode == 1) secondDistance = secondBox->value();
        if (shownMode == 2) angle = secondBox->value();
        const QSignalBlocker blocker(secondBox);
        if (mode == 2) {
            secondLabel->setText(QStringLiteral("Angolo con la faccia di riferimento (gradi):"));
            secondBox->setSuffix(QStringLiteral(" °"));
            secondBox->setRange(0.01, 179.99);
            secondBox->setValue(angle);
        } else {
            secondLabel->setText(QStringLiteral("Seconda distanza (altra faccia):"));
            secondBox->setLengthMeasurement(true);
            secondBox->setRange(0.000001, 100000.0);
            secondBox->setValue(secondDistance);
        }
        shownMode = mode;
        form->setRowVisible(modeBox, isChamfer);
        form->setRowVisible(secondBox, isChamfer && mode != 0);
        form->setRowVisible(flipBox, isChamfer && mode != 0);
        form->setRowVisible(runoutBox, isChamfer);
        dialog.adjustSize();
    };
    const auto currentSpec = [&] {
        ChamferSpec spec;
        spec.mode = modeBox->currentIndex();
        spec.second = secondBox->value();
        spec.flip = flipBox->isChecked();
        // Raccordi e smussi condividono il flag già salvato dal formato 58.
        spec.fillet.propagate = propagateBox->isChecked();
        spec.tangentRunout = currentChamfer() && !spec.fillet.propagate && runoutBox->isChecked();
        return spec;
    };
    describe();
    auto *edgesLabel = new GeometryReferenceList(dialog, viewport, QStringLiteral("blendEdges"));
    form->addRow(QStringLiteral("Spigoli:"), edgesLabel);
    auto *previewLabel = new FunctionMessage(pickInView ? QStringLiteral("seleziona almeno uno spigolo nella vista")
                                               : QStringLiteral("Anteprima in calcolo..."), &dialog);
    previewLabel->setObjectName(QStringLiteral("functionPreviewMessage"));
    form->addRow(QStringLiteral("Anteprima:"), previewLabel);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QPushButton *edgesButton = buttons->addButton(QStringLiteral("Spigoli..."), QDialogButtonBox::ActionRole);
    edgesButton->setToolTip(QStringLiteral("Torna alla scelta degli spigoli (quelli di adesso restano scelti)"));
    QObject::connect(edgesButton, &QPushButton::clicked, &dialog, [&dialog, &result] {
        result.reselect = true;
        dialog.reject();
    });
    edgesButton->setVisible(!pickInView);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const auto refresh = [&] {
        const QString operation = currentChamfer() ? QStringLiteral("chamfer") : QStringLiteral("fillet");
        dialog.setProperty("operationIllustrationId", operation);
        for (QWidget *widget : dialog.findChildren<QWidget *>())
            if (auto *image = dynamic_cast<ForgeCad::Gui::OperationIllustration *>(widget)) image->setOperation(operation);
        if (auto *tabs = dialog.findChild<QTabWidget *>(QStringLiteral("functionPanelTabs"))) {
            tabs->setTabText(0, currentChamfer() ? QStringLiteral("Smusso") : QStringLiteral("Costante"));
            tabs->setTabIcon(0, ForgeCad::Gui::operationPanelIcon(operation));
        }
        edgesLabel->setEdges(selectedBase, selectedEdges);
        if (!previewStarted || selectedBase < 0 || selectedEdges.isEmpty()) {
            previewLabel->setText(QStringLiteral("seleziona almeno uno spigolo nella vista"));
            viewport->clearBlendPreview();
            return;
        }
        previewLabel->setText(QStringLiteral("in calcolo..."));
        viewport->requestBlendPreview(selectedBase, selectedEdges, sizeBox->value(), currentChamfer(), hidden, currentSpec());
    };
    viewport->setPreviewCallback([previewLabel](const QString &error) {
        setFunctionPreviewResult(previewLabel, error);
    });
    sizeBox->setKeyboardTracking(false);
    secondBox->setKeyboardTracking(false);
    sizeBox->onReturn = refresh;
    secondBox->onReturn = refresh;
    QObject::connect(sizeBox, &QDoubleSpinBox::editingFinished, &dialog, refresh);
    QObject::connect(secondBox, &QDoubleSpinBox::editingFinished, &dialog, refresh);
    QObject::connect(flipBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(propagateBox, &QCheckBox::toggled, &dialog, [&](bool checked) {
        runoutBox->setEnabled(!checked);
        refresh();
    });
    QObject::connect(runoutBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(modeBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        describe();
        refresh();
    });
    if (chamferBox) QObject::connect(chamferBox, &QCheckBox::toggled, &dialog, [&] {
        describe();
        refresh();
    });
    if (pickInView) {
        dialog.setActiveStep(edgesLabel, QStringLiteral("Spigoli"));
        viewport->setEdgePickPanelKeyCallbacks(
            [buttons] {
                if (QPushButton *ok = buttons->button(QDialogButtonBox::Ok)) ok->click();
            },
            [&dialog] { dialog.reject(); });
        viewport->setEdgePickChangedCallback([&](int body, QVector<EdgePoint> changed) {
            selectedBase = body;
            selectedEdges = std::move(changed);
            refresh();
        });
        // Il primo calcolo parte dal ciclo eventi successivo: il pannello e'
        // gia' visibile quando l'eventuale faccia preselezionata viene elaborata.
        QTimer::singleShot(0, &dialog, [viewport, &previewStarted] {
            previewStarted = true;
            viewport->enableEdgePickPreview();
        });
    }
    refresh();
    sizeBox->selectAll();
    const auto commit = [&] {
        if (selectedBase < 0 || selectedEdges.isEmpty()) return QStringLiteral("Seleziona almeno uno spigolo nella vista.");
        return apply(selectedBase, selectedEdges, sizeBox->value(), currentChamfer(), currentSpec());
    };
    if (pickInView)
        result.applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, commit);
    else
        result.applied = runUntilApplied(dialog, form, buttons, commit);
    if (pickInView) {
        viewport->setEdgePickPanelKeyCallbacks({}, {});
        viewport->setEdgePickChangedCallback({});
        viewport->endEdgePick(true);
    }
    viewport->setPreviewCallback({});
    viewport->closeFunctionPreview();
    result.size = sizeBox->value();
    result.chamfer = currentChamfer();
    result.spec = currentSpec();
    return result;
}

bool scaleDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &definition,
                        const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<int> candidates = viewport->resultBodiesBefore(replaced);
    if (candidates.isEmpty()) {
        QMessageBox::information(parent, title, QStringLiteral("Nella scena non ci sono corpi da scalare."));
        return false;
    }
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("scale"), {QStringLiteral("Scala"), QStringLiteral("Modifica scala")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *bodyBox = new QComboBox(&dialog);
    for (int index : candidates) bodyBox->addItem(logicalBodyLabel(viewport, index));
    bodyBox->setCurrentIndex(qMax(0, int(candidates.indexOf(definition.firstBody))));
    bodyBox->setEnabled(replaced < 0);
    BodyPicker picker(dialog, viewport, replaced, candidates, bodyBox);
    auto *factorBox = new ForgeCad::ExpressionSpinBox(&dialog);
    factorBox->setLengthMeasurement(false);
    factorBox->setDecimals(6);
    factorBox->setRange(0.000001, 1000000.0);
    factorBox->setValue(definition.scaleFactor);
    auto *centerBox = new QComboBox(&dialog);
    centerBox->addItems({QStringLiteral("Origine"), QStringLiteral("Baricentro del solido"), QStringLiteral("Punto")});
    centerBox->setCurrentIndex(qBound(0, definition.scaleCenterMode, 2));
    ForgeCad::ExpressionSpinBox *coordinates[3];
    auto *pointRow = new QWidget(&dialog);
    auto *pointLayout = new QHBoxLayout(pointRow);
    pointLayout->setContentsMargins(0, 0, 0, 0);
    const double initial[3] = {definition.scaleCenter.x, definition.scaleCenter.y, definition.scaleCenter.z};
    for (int k = 0; k < 3; ++k) {
        coordinates[k] = new ForgeCad::ExpressionSpinBox(pointRow);
        coordinates[k]->setDecimals(6);
        coordinates[k]->setRange(-1e6, 1e6);
        coordinates[k]->setValue(initial[k]);
        coordinates[k]->setPrefix(QStringList{QStringLiteral("X "), QStringLiteral("Y "), QStringLiteral("Z ")}.at(k));
        pointLayout->addWidget(coordinates[k]);
    }
    form->addRow(QStringLiteral("Corpo:"), picker.row(bodyBox));
    form->addRow(QStringLiteral("Fattore di scala:"), factorBox);
    form->addRow(QStringLiteral("Centro:"), centerBox);
    form->addRow(QStringLiteral("Punto:"), pointRow);
    const PreviewScope scope(viewport, dialog, form, replaced);
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.operation = -1;
        d.feature = BodyFeature::Scale;
        d.firstBody = candidates.at(bodyBox->currentIndex());
        d.scaleFactor = factorBox->value();
        d.scaleCenterMode = centerBox->currentIndex();
        d.scaleCenter = {coordinates[0]->value(), coordinates[1]->value(), coordinates[2]->value()};
        return d;
    };
    const auto refresh = [&] {
        pointRow->setEnabled(centerBox->currentIndex() == 2);
        if (picker.waiting()) {
            scope.label->setText(picker.hint());
            viewport->clearPreview();
            return;
        }
        scope.request(current());
    };
    picker.changed = refresh;
    picker.install();
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(centerBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(factorBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    for (QDoubleSpinBox *box : coordinates) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    // Senza un corpo selezionato prima del comando lo si sceglie nella vista.
    if (replaced < 0 && !candidates.contains(definition.firstBody)) picker.start(true);
    refresh();
    factorBox->selectAll();
    const auto run = [&] {
        if (picker.waiting()) return picker.hint();
        picker.stop();
        return apply(current());
    };
    return runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, run);
}

bool patternDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                          const std::function<QString(const ExtrusionObject &)> &apply) {
    if (initial.pattern.kind >= 3) return fillPatternDialog(window,viewport,title,replaced,initial,apply);
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    ExtrusionObject patternInitial = initial;
    if (initial.patternComponent > 0 && initial.firstBody >= 0 && initial.firstBody < bodies.size()) {
        replaced = initial.firstBody;
        patternInitial = bodies.at(replaced);
    }
    const QVector<int> results = viewport->resultBodiesBefore(replaced);
    QVector<int> candidates = results;
    const int limit = replaced < 0 ? viewport->historyPosition() : replaced;
    for (int i = 0; i < limit; ++i)
        if (!bodies.at(i).historyRebuildPending && !bodies.at(i).suppressed && bodies.at(i).error.isEmpty() && bodies.at(i).forgeBody
            && ForgeCad::patternFeatureSupported(bodies.at(i)) && !candidates.contains(i)) candidates.append(i);
    if (replaced >= 0 && patternInitial.firstBody >= 0 && patternInitial.firstBody < limit
        && !candidates.contains(patternInitial.firstBody)) candidates.append(patternInitial.firstBody);
    if (candidates.isEmpty()) {
        QMessageBox::information(window, title, QStringLiteral("Nella scena non ci sono corpi da ripetere."));
        return false;
    }
    ExtrusionObject definition = patternInitial;
    definition.feature = BodyFeature::Pattern;
    definition.operation = -1;
    PatternParameters &p = definition.pattern;
    const bool preselected = candidates.contains(definition.firstBody);
    if (!preselected) definition.firstBody = -1;
    if (replaced < 0 && preselected && !results.contains(definition.firstBody)) p.featureOnly = true;
    // Riferimenti di partenza: asse X (lineare), asse Z (circolare), piano YZ (specchio).
    const auto defaultRef = [](int kind) {
        GeometryRef ref;
        ref.kind = kind == 2 ? 1 : 2;
        ref.index = kind == 0 ? 0 : 2;
        return ref;
    };
    if (p.refs.isEmpty()) p.refs = {defaultRef(p.kind)};
    if (p.refs.size() < 2) {
        GeometryRef y;
        y.kind = 2;
        y.index = 1;
        p.refs.append(y);
    }
    // Il blocco della finestra e' gestito qui per lasciare selezionabile
    // la storyboard. Il lock automatico di showEvent la disabiliterebbe di nuovo.
    FunctionDialogPanel dialog(window, false);
    dialog.setSizeIdentity(QStringLiteral("pattern"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *steps = new QWidget(&dialog);
    auto *stepsLayout = new QHBoxLayout(steps);
    stepsLayout->setContentsMargins(0, 0, 0, 0);
    auto *sourceStep = new QPushButton(QStringLiteral("1. Sorgente"), steps);
    auto *referenceStep = new QPushButton(QStringLiteral("2. Riferimento"), steps);
    auto *parametersStep = new QPushButton(QStringLiteral("3. Parametri"), steps);
    sourceStep->setObjectName(QStringLiteral("patternSourceStep"));
    referenceStep->setObjectName(QStringLiteral("patternReferenceStep"));
    parametersStep->setObjectName(QStringLiteral("patternParametersStep"));
    for (auto *step : {sourceStep, referenceStep, parametersStep}) {
        step->setCheckable(true);
        step->setStyleSheet(QStringLiteral("QPushButton:checked { font-weight: 600; border: 1px solid #e8b65b; }"));
        stepsLayout->addWidget(step);
    }
    auto *stepHint = new QLabel(&dialog);
    stepHint->setObjectName(QStringLiteral("patternStepHint"));
    stepHint->setWordWrap(true);
    form->addRow(steps);
    form->addRow(stepHint);
    auto *bodyBox = new QComboBox(&dialog);
    bodyBox->setObjectName(QStringLiteral("patternBody"));
    for (int index : candidates) {
        QString label = logicalBodyLabel(viewport, index);
        if (ForgeCad::patternFeatureSupported(bodies.at(index)) && !bodies.at(index).name.isEmpty())
            label += QStringLiteral(" — ") + bodies.at(index).name;
        bodyBox->addItem(label, index);
    }
    bodyBox->setCurrentIndex(int(candidates.indexOf(definition.firstBody)));
    bodyBox->setPlaceholderText(QStringLiteral("Scegli dalla vista o dalla storyboard"));
    BodyPicker picker(dialog, viewport, replaced, candidates, bodyBox);
    auto *kindBox = new QComboBox(&dialog);
    kindBox->setObjectName(QStringLiteral("patternKind"));
    kindBox->addItems({QStringLiteral("Lineare"), QStringLiteral("Circolare"), QStringLiteral("Specchio")});
    kindBox->setCurrentIndex(qBound(0, p.kind, 2));
    auto *whatBox = new QComboBox(&dialog);
    whatBox->setObjectName(QStringLiteral("patternWhat"));
    whatBox->setToolTip(QStringLiteral("Il corpo intero ripete il risultato della sorgente. Una funzione ripete il materiale aggiunto o sottratto al corpo di base."));
    whatBox->addItems({QStringLiteral("Il corpo intero"), QStringLiteral("Una funzione")});
    whatBox->setCurrentIndex(p.featureOnly ? 1 : 0);
    auto *sourceRow = picker.row(bodyBox);
    auto *sourcePick = sourceRow->findChild<QPushButton *>();
    sourcePick->setObjectName(QStringLiteral("patternSourcePick"));
    sourcePick->setText(QStringLiteral("Scegli sorgente"));
    sourcePick->setToolTip(QStringLiteral("Seleziona una funzione nella storyboard oppure una faccia nella viewport. Un altro clic termina la scelta."));
    form->addRow(QStringLiteral("Tipo:"), kindBox);
    form->addRow(QStringLiteral("Ripeti:"), whatBox);
    form->addRow(QStringLiteral("Sorgente:"), sourceRow);
    auto *refLabel = new QLabel(&dialog), *refLabel2 = new QLabel(QStringLiteral("Direzione 2:"), &dialog);
    auto *refButton = new QPushButton(&dialog), *refButton2 = new QPushButton(&dialog);
    refButton->setObjectName(QStringLiteral("patternReferencePick"));
    refButton->setToolTip(QStringLiteral("Scegli nella vista"));
    refButton2->setToolTip(QStringLiteral("Scegli nella vista"));
    auto *flipBox = new QCheckBox(QStringLiteral("Inverti il verso"), &dialog);
    flipBox->setChecked(p.flip);
    const auto spin = [&dialog](double value, double lo, double hi, const QString &suffix = QString()) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setSuffix(suffix);
        return box;
    };
    auto *countBox = new QSpinBox(&dialog);
    countBox->setObjectName(QStringLiteral("patternCount"));
    countBox->setRange(1, 500);
    countBox->setValue(p.count);
    QDoubleSpinBox *spacingBox = spin(p.spacing, -1e6, 1e6);
    QDoubleSpinBox *angleBox = spin(p.angle, -360.0, 360.0, QStringLiteral(" °"));
    auto *fitBorders = new QPushButton(QStringLiteral("Calcola dai bordi"), &dialog);
    fitBorders->setObjectName(QStringLiteral("patternFitBorders"));
    fitBorders->setToolTip(QStringLiteral("Calcola le istanze totali, originale compreso, per chiudere il giro con i bordi coincidenti. Scegli il corpo di superficie e il suo asse."));
    auto *fitResult = new QLabel(&dialog);
    fitResult->setObjectName(QStringLiteral("patternFitResult"));
    fitResult->setWordWrap(true);
    fitResult->hide();
    auto *spreadBox = new QCheckBox(QStringLiteral("Angolo totale (istanze distribuite; 360 = giro intero)"), &dialog);
    spreadBox->setChecked(p.spread);
    auto *keepBox = new QCheckBox(QStringLiteral("Tieni anche il corpo di partenza"), &dialog);
    keepBox->setChecked(p.keepOriginal);
    auto *secondBox = new QCheckBox(QStringLiteral("Seconda direzione (griglia)"), &dialog);
    secondBox->setChecked(p.count2 > 1);
    auto *flipBox2 = new QCheckBox(QStringLiteral("Inverti il verso 2"), &dialog);
    flipBox2->setChecked(p.flip2);
    auto *countBox2 = new QSpinBox(&dialog);
    countBox2->setRange(1, 500);
    countBox2->setValue(qMax(2, p.count2));
    QDoubleSpinBox *spacingBox2 = spin(p.spacing2, -1e6, 1e6);
    form->addRow(refLabel, refButton);
    form->addRow(QString(), flipBox);
    form->addRow(QStringLiteral("Istanze:"), countBox);
    form->addRow(QString(), fitBorders);
    form->addRow(fitResult);
    form->addRow(QStringLiteral("Passo:"), spacingBox);
    form->addRow(QStringLiteral("Angolo:"), angleBox);
    form->addRow(QString(), spreadBox);
    form->addRow(QString(), keepBox);
    form->addRow(QString(), secondBox);
    form->addRow(refLabel2, refButton2);
    form->addRow(QString(), flipBox2);
    form->addRow(QStringLiteral("Istanze 2:"), countBox2);
    form->addRow(QStringLiteral("Passo 2:"), spacingBox2);
    auto *occurrences = new QListWidget(&dialog);
    occurrences->setObjectName(QStringLiteral("patternOccurrences"));
    occurrences->setMaximumHeight(150);
    occurrences->setToolTip(QStringLiteral("Togli la spunta per escludere un'occorrenza; rimettila per ripristinarla."));
    form->addRow(QStringLiteral("Occorrenze attive:"), occurrences);
    auto *variations = new ForgeCad::PatternVariationEditor(&dialog);
    int draftMode = whatBox->currentIndex();
    QVector<PatternVariation> variationDrafts[2];
    variations->setVariations(p.variations);
    form->addRow(QStringLiteral("Variazioni:"), variations);
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    status->setObjectName(QStringLiteral("patternError"));
    status->hide();
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;

    int active = -1;  // riferimento in scelta nella vista
    const auto roles = [&](int slot) {
        if (slot == 1) return int(ForgeCad::DatumRoleLine | ForgeCad::DatumRolePlane);
        return p.kind == 0 ? int(ForgeCad::DatumRoleLine | ForgeCad::DatumRolePlane) : p.kind == 1 ? int(ForgeCad::DatumRoleLine) : int(ForgeCad::DatumRolePlane);
    };
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
        status->setVisible(error && !text.isEmpty());
    };
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.patternComponent = -1; // anteprima di tutte le occorrenze
        d.firstBody = bodyBox->currentIndex() < 0 ? -1 : candidates.at(bodyBox->currentIndex());
        d.pattern.kind = kindBox->currentIndex();
        d.pattern.featureOnly = whatBox->currentIndex() == 1;
        d.secondBody = -1;
        if (d.pattern.featureOnly && d.firstBody >= 0)
            for (int result : results)
                if (result > d.firstBody && bodies.at(result).modelBodyId == bodies.at(d.firstBody).modelBodyId
                    && bodies.at(result).modelBodyId != 0) d.secondBody = result;
        if (replaced >= 0 && patternInitial.secondBody >= 0 && d.firstBody == patternInitial.firstBody && d.pattern.featureOnly)
            d.secondBody = patternInitial.secondBody;
        d.pattern.flip = flipBox->isChecked();
        d.pattern.count = countBox->value();
        d.pattern.spacing = spacingBox->value();
        d.pattern.angle = angleBox->value();
        d.pattern.spread = spreadBox->isChecked();
        d.pattern.keepOriginal = keepBox->isChecked();
        const bool grid = d.pattern.kind == 0 && secondBox->isChecked();
        d.pattern.count2 = grid ? countBox2->value() : 1;
        d.pattern.flip2 = flipBox2->isChecked();
        d.pattern.spacing2 = spacingBox2->value();
        d.pattern.variations = d.pattern.kind != 2 ? variations->variations() : QVector<PatternVariation>{};
        d.pattern.refs = p.refs;
        if (!grid) d.pattern.refs.resize(1);
        return d;
    };
    const auto refresh = [&] {
        fitResult->hide();
        const int kind = kindBox->currentIndex();
        p.kind = kind;
        const int source = bodyBox->currentIndex() < 0 ? -1 : candidates.at(bodyBox->currentIndex());
        const bool feature = source >= 0 && ForgeCad::patternFeatureSupported(bodies.at(source));
        const bool validSource = source >= 0 && (whatBox->currentIndex() == 0 || feature);
        refLabel->setText(kind == 0 ? QStringLiteral("Direzione:") : kind == 1 ? QStringLiteral("Asse:") : QStringLiteral("Piano di simmetria:"));
        const auto text = [&](int slot) {
            const GeometryRef &ref = p.refs.at(slot);
            QString t = ref.kind >= 0 ? ForgeCad::geometryRefText(ref, viewport->sketches(), viewport->extrusions()) : QStringLiteral("(da scegliere)");
            if (slot == active) t = QStringLiteral("▶ ") + t + QStringLiteral("  - clicca nella vista");
            return t;
        };
        refButton->setText(text(0));
        refButton2->setText(text(1));
        const bool grid = kind == 0 && secondBox->isChecked();
        {
            const QSignalBlocker blocker(occurrences);
            occurrences->clear();
            const qint64 total = kind == 2 ? 2 : qint64(countBox->value()) * (grid ? countBox2->value() : 1);
            if (total <= 501) for (int i = 0; i < total; ++i) {
                if (kind == 2 && i == 0 && !keepBox->isChecked() && whatBox->currentIndex() == 0) continue;
                auto *item = new QListWidgetItem(i == 0 ? QStringLiteral("1 — originale")
                    : grid ? QStringLiteral("%1 — riga %2, colonna %3").arg(i + 1).arg(i / countBox->value() + 1).arg(i % countBox->value() + 1)
                           : QStringLiteral("%1").arg(i + 1), occurrences);
                item->setData(Qt::UserRole, i);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(p.excluded.contains(i) ? Qt::Unchecked : Qt::Checked);
            }
        }
        variations->setContext(current(), viewport->sketches(), bodies);
        form->setRowVisible(variations, kind != 2 || !variations->variations().isEmpty());
        form->setRowVisible(flipBox, kind != 2);
        form->setRowVisible(countBox, kind != 2);
        form->setRowVisible(spacingBox, kind == 0);
        form->setRowVisible(angleBox, kind == 1);
        form->setRowVisible(spreadBox, kind == 1);
        form->setRowVisible(fitBorders, kind == 1 && whatBox->currentIndex() == 0);
        form->setRowVisible(keepBox, kind == 2 && whatBox->currentIndex() == 0);
        form->setRowVisible(secondBox, kind == 0);
        for (QWidget *w : {static_cast<QWidget *>(refButton2), static_cast<QWidget *>(flipBox2), static_cast<QWidget *>(countBox2),
                           static_cast<QWidget *>(spacingBox2)})
            form->setRowVisible(w, grid);
        QVector<GeometryRef> marks{p.refs.at(0)};
        if (grid) marks.append(p.refs.at(1));
        viewport->setReferenceMarks(marks);
        const bool choosingSource = !validSource || picker.active();
        const int step = choosingSource ? 1 : active >= 0 ? 2 : 3;
        const QString referenceName = kind == 0 ? QStringLiteral("Direzione") : kind == 1 ? QStringLiteral("Asse") : QStringLiteral("Piano");
        if (!picker.active()) {
            if (active >= 0) dialog.setActiveStep(active ? refButton2 : refButton, active ? QStringLiteral("Direzione 2") : referenceName);
            else dialog.setActiveStep(nullptr);
        }
        sourceStep->setChecked(step == 1);
        referenceStep->setChecked(step == 2);
        parametersStep->setChecked(step == 3);
        sourceStep->setText(validSource ? QStringLiteral("1. Sorgente ✓") : QStringLiteral("1. Sorgente"));
        referenceStep->setText(QStringLiteral("2. %1%2").arg(referenceName, validSource && active < 0 ? QStringLiteral(" ✓") : QString()));
        referenceStep->setEnabled(validSource);
        parametersStep->setEnabled(validSource);
        refButton->setEnabled(validSource);
        refButton2->setEnabled(validSource);
        for (QWidget *w : QList<QWidget *>{flipBox, countBox, spacingBox, angleBox, spreadBox, keepBox,
                          secondBox, flipBox2, countBox2, spacingBox2, occurrences}) w->setEnabled(step == 3);
        fitBorders->setEnabled(step == 3 && kind == 1 && whatBox->currentIndex() == 0
            && source >= 0 && bodies.at(source).forgeBody && bodies.at(source).forgeBody->isSheet());
        sourcePick->setText(picker.active() ? QStringLiteral("Termina scelta") : QStringLiteral("Scegli sorgente"));
        if (step == 1) stepHint->setText(picker.active()
            ? QStringLiteral("Passaggio 1 di 3 — Scegli la sorgente. Clicca una funzione nella storyboard o una faccia nella viewport; puoi usare anche l'elenco Sorgente.")
            : QStringLiteral("Passaggio 1 di 3 — Scegli la sorgente nella storyboard o nell'elenco. Premi Scegli sorgente per selezionarla dalla viewport."));
        else if (step == 2) stepHint->setText(QStringLiteral("Passaggio 2 di 3 — Scegli %1 nella viewport. Esc annulla questa scelta e conserva il riferimento precedente.").arg(referenceName.toLower()));
        else stepHint->setText(QStringLiteral("Passaggio 3 di 3 — Regola istanze e misure, poi premi OK. Sorgente: %1. %2: %3.")
            .arg(bodyBox->currentText(), referenceName, ForgeCad::geometryRefText(p.refs.at(0), viewport->sketches(), viewport->extrusions())));
        const bool canVary = variations->hasParameters() || !variations->variations().isEmpty();
        const bool variable = step == 3 && kind != 2 && canVary;
        variations->setEnabled(variable);
        variations->setToolTip(validSource && !canVary
            ? QStringLiteral("La sorgente selezionata non ha parametri variabili.") : QString());
        viewport->setParameterDimensions(variable ? variations->dimensions() : QVector<PatternVariation>{},
            variable ? variations->variations() : QVector<PatternVariation>{},
            variable ? std::function<void(const PatternVariation &)>([&](const PatternVariation &ref) {
                variations->selectParameter(ref);
                if (auto *scroll = dialog.findChild<QScrollArea *>("functionDialogScroll"))
                    scroll->ensureWidgetVisible(variations, 0, 20);
            }) : std::function<void(const PatternVariation &)>{});
        buttons->button(QDialogButtonBox::Ok)->setEnabled(step == 3);
        form->setRowVisible(scope->label, step == 3);
        if (step != 3) {
            viewport->clearPreview();
            return;
        }
        scope->request(current());
    };
    QObject::connect(fitBorders, &QPushButton::clicked, &dialog, [&] {
        const auto d = current();
        ForgeCad::ResolvedRef axis;
        QString error;
        int count = 0;
        double gap = 0;
        if (d.firstBody < 0 || d.pattern.refs.isEmpty()) return;
        const int owner = replaced < 0 ? viewport->historyPosition() : replaced;
        if (!ForgeCad::resolveGeometryRef(d.pattern.refs.first(), owner, viewport->sketches(), bodies, axis, &error)
            || !axis.hasLine) {
            fitResult->setText(error.isEmpty() ? QStringLiteral("Scegli un asse di rotazione valido.") : error);
            fitResult->show();
            return;
        }
        if (!ForgeCad::fitCircularPatternBorders(bodies.at(d.firstBody).forgeBody, axis.point, axis.direction, count, gap, &error)) {
            fitResult->setText(error);
            fitResult->show();
            return;
        }
        {
            const QSignalBlocker blockCount(countBox), blockAngle(angleBox), blockSpread(spreadBox);
            countBox->setValue(count);
            angleBox->setValue(360);
            spreadBox->setChecked(true);
        }
        refresh();
        QString message = QStringLiteral("%1 spicchi totali (%2 copie + originale), passo %3°. Bordi coincidenti.")
            .arg(count).arg(count - 1).arg(360.0 / count, 0, 'g', 10);
        if (!p.excluded.isEmpty()) message += QStringLiteral(" Riattiva tutte le occorrenze escluse per completare il giro.");
        fitResult->setText(message);
        fitResult->show();
    });
    variations->changed = refresh;
    QObject::connect(occurrences, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem *item) {
        const int occurrence = item->data(Qt::UserRole).toInt();
        p.excluded.removeAll(occurrence);
        if (item->checkState() == Qt::Unchecked) p.excluded.append(occurrence);
        refresh();
    });
    picker.resolve = [&](const GeometryRef &ref) {
        if (ref.kind != 5) return -1;
        const int source = whatBox->currentIndex() == 1 ? viewport->sourceFeatureForFace(ref)
            : resultBodyForPick(viewport, results, ref.index);
        return candidates.contains(source) ? source : -1;
    };
    picker.changed = refresh;
    picker.message = setStatus;
    picker.starting = [&] { active = -1; setStatus({}, false); };
    const auto pick = [&](int slot) {
        setStatus({}, false);
        picker.stop();
        active = slot;
        const QString error = viewport->beginReferencePick(roles(slot), replaced);
        if (!error.isEmpty()) {
            active = -1;
            setStatus(error, true);
            return;
        }
        refresh();
    };
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            if (picker.handle(picked, ref)) return;
            if (picked && active >= 0) {
                if (ForgeCad::geometryRefRoles(ref, viewport->sketches()) & roles(active)) p.refs[active] = ref;
                else setStatus(QStringLiteral("Questo riferimento non va bene qui."), true);
            }
            active = -1;
            refresh();
        });
    };
    QObject::connect(sourceStep, &QPushButton::clicked, &dialog, [&] { picker.start(); refresh(); });
    QObject::connect(referenceStep, &QPushButton::clicked, &dialog, [&] { pick(0); });
    QObject::connect(parametersStep, &QPushButton::clicked, &dialog, [&] {
        picker.stop(); viewport->cancelReferencePick(); active = -1; setStatus({}, false); refresh();
    });
    QObject::connect(refButton, &QPushButton::clicked, &dialog, [&] { pick(0); });
    QObject::connect(refButton2, &QPushButton::clicked, &dialog, [&] { pick(1); });
    QObject::connect(kindBox, &QComboBox::currentIndexChanged, &dialog, [&](int kind) {
        // Il riferimento che non vale per il tipo nuovo torna quello di partenza.
        if (!(ForgeCad::geometryRefRoles(p.refs.at(0), viewport->sketches()) & (kind == 0 ? int(ForgeCad::DatumRoleLine | ForgeCad::DatumRolePlane) : kind == 1 ? int(ForgeCad::DatumRoleLine) : int(ForgeCad::DatumRolePlane))))
            p.refs[0] = defaultRef(kind);
        if (active >= 0) viewport->cancelReferencePick();  // la scelta del corpo invece continua
        active = -1;
        refresh();
    });
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        for (auto &draft : variationDrafts) draft.clear();
        variations->setVariations({});
        picker.stop();
        if (active >= 0) viewport->cancelReferencePick();
        active = -1;
        setStatus({}, false);
        refresh();
    });
    QObject::connect(whatBox, &QComboBox::currentIndexChanged, &dialog, [&](int mode) {
        variationDrafts[draftMode] = variations->variations();
        draftMode = mode;
        variations->setVariations(variationDrafts[draftMode]);
        setStatus({}, false);
        if (bodyBox->currentIndex() < 0 || (whatBox->currentIndex() == 1
            && !ForgeCad::patternFeatureSupported(bodies.at(candidates.at(bodyBox->currentIndex()))))) picker.start();
        refresh();
    });
    for (QCheckBox *box : {flipBox, spreadBox, keepBox, secondBox, flipBox2}) QObject::connect(box, &QCheckBox::toggled, &dialog, refresh);
    for (QSpinBox *box : {countBox, countBox2}) QObject::connect(box, &QSpinBox::valueChanged, &dialog, refresh);
    for (QDoubleSpinBox *box : {spacingBox, angleBox, spacingBox2}) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        if (bodyBox->currentIndex() < 0 || picker.waiting()) return picker.hint();
        if (whatBox->currentIndex() == 1 && !ForgeCad::patternFeatureSupported(bodies.at(candidates.at(bodyBox->currentIndex()))))
            return QStringLiteral("Scegli una funzione da ripetere.");
        return apply(current());
    };
    QDockWidget *dock = window->findChild<QDockWidget *>(QStringLiteral("modelDock"));
    auto *tree = dock ? dynamic_cast<StoryboardTree *>(dock->widget()) : nullptr;
    const bool dockWasEnabled = dock && dock->isEnabled();
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        installPicker();
        if (tree) {
            tree->setSourcePickCallback([&](int index, bool whole) {
                if (whole) index = viewport->modelBodyTip(index);
                if (!candidates.contains(index)) return setStatus(QStringLiteral("Questa sorgente non e' disponibile in questo punto della storia."), true);
                picker.stop(); viewport->cancelReferencePick(); active = -1;
                { const QSignalBlocker block(bodyBox); bodyBox->setCurrentIndex(candidates.indexOf(index)); }
                whatBox->setCurrentIndex(!whole && ForgeCad::patternFeatureSupported(bodies.at(index)) ? 1 : 0);
                // Il cambio esplicito sblocca anche la prima scelta obbligatoria.
                QMetaObject::invokeMethod(bodyBox, "currentIndexChanged", Qt::DirectConnection, Q_ARG(int, bodyBox->currentIndex()));
                refresh();
            });
            dock->setEnabled(true);
        }
        if (replaced < 0 && !preselected) picker.start(true);
        refresh();
    });
    if (tree) {
        tree->setSourcePickCallback({});
        dock->setEnabled(dockWasEnabled);
    }
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    viewport->setParameterDimensions({}, {});
    scope.reset();
    return accepted;
}

namespace {

// Risultato di estrusione e rivoluzione. In automatico la costruzione decide
// sulla geometria: sottrae se la funzione interseca un solido, altrimenti
// applica l'operazione di partenza. La scelta a mano ha sempre la precedenza.
class ResultOperation {
public:
    ResultOperation(QDialog &dialog, const ExtrusionObject &initial, int replaced, int withoutOverlap)
        : box(new QComboBox(&dialog)), automatic(new QCheckBox(QStringLiteral("Sottrai in automatico se interseca un solido"), &dialog)),
          chosen_(qBound(0, initial.mergeOperation, 2)), withoutOverlap_(withoutOverlap),
          creating_(replaced < 0 && initial.mergeOperation != 2) {
        box->setObjectName(QStringLiteral("resultOperation"));
        box->addItems({QStringLiteral("Corpo nuovo"), QStringLiteral("Unisci ai solidi"), QStringLiteral("Sottrai dai solidi")});
        automatic->setObjectName(QStringLiteral("resultAutomaticCut"));
        automatic->setToolTip(QStringLiteral("Il risultato segue la geometria: Sottrai dove la funzione entra in un solido visibile,\n"
                                             "altrimenti l'operazione scelta. Scegliere un risultato dall'elenco disattiva l'automatico."));
        refresh(false);
    }
    void connect(QDialog &dialog, const std::function<void()> &changed) {
        const auto choose = [this, &changed](int index) {
            if (preference_ == false && chosen_ == index) return;
            chosen_ = index;
            preference_ = false;
            changed();
        };
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, choose);
        QObject::connect(box, &QComboBox::activated, &dialog, choose);  // anche la voce gia' mostrata
        QObject::connect(automatic, &QCheckBox::toggled, &dialog, [this, &changed](bool on) {
            chosen_ = box->currentIndex();
            preference_ = on;
            changed();
        });
    }
    // In modifica resta l'operazione salvata finche' non si inverte il verso.
    bool isAutomatic() const { return preference_.value_or(creating_ || reversed_); }
    void refresh(bool reversed) {
        reversed_ = reversed;
        const QSignalBlocker boxBlocker(box), automaticBlocker(automatic);
        automatic->setChecked(isAutomatic());
        if (!isAutomatic() || !shown_) box->setCurrentIndex(chosen_);
        shown_ = true;
    }
    void apply(ExtrusionObject &definition) const {
        definition.mergeCutOnOverlap = isAutomatic();
        definition.mergeOperation = isAutomatic() && chosen_ == 2 ? withoutOverlap_ : chosen_;
    }
    void showResult(int operation) {
        if (!isAutomatic() || operation < 0) return;
        const QSignalBlocker blocker(box);
        box->setCurrentIndex(operation);
    }

    QComboBox *box;
    QCheckBox *automatic;

private:
    int chosen_, withoutOverlap_;
    bool creating_, reversed_ = false, shown_ = false;
    std::optional<bool> preference_;
};

}

// Aree dello schizzo usate dalla funzione: finche' il pannello e' aperto ogni
// clic nella vista aggiunge o toglie un'area. Senza scelta vale tutto il profilo.
struct SketchAreaChoice {
    CadViewport *viewport;
    QVector<SketchRegionRef> references;
    QWidget *row;
    QLabel *text;
    QPushButton *all;
    std::function<void()> changed;

    SketchAreaChoice(QDialog &dialog, CadViewport *target, const QVector<SketchRegionRef> &initial) : viewport(target), references(initial) {
        row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        text = new QLabel(row);
        text->setObjectName(QStringLiteral("sketchAreas"));
        text->setWordWrap(true);
        all = new QPushButton(QStringLiteral("Tutto il profilo"), row);
        all->setObjectName(QStringLiteral("sketchAreasAll"));
        all->setToolTip(QStringLiteral("Toglie la scelta delle aree e usa l'intero schizzo"));
        layout->addWidget(text, 1);
        layout->addWidget(all);
        row->setToolTip(QStringLiteral("Clicca nella vista dentro le aree racchiuse dello schizzo per usare solo quelle.\n"
                                       "Un secondo clic toglie l'area."));
    }
    ~SketchAreaChoice() { viewport->endSketchAreaPick(); }
    SketchAreaChoice(const SketchAreaChoice &) = delete;
    SketchAreaChoice &operator=(const SketchAreaChoice &) = delete;

    void begin(int sketch) {
        viewport->beginSketchAreaPick(sketch, references, [this, sketch](const QVector<SketchRegionRef> &chosen) {
            references = chosen;
            show(sketch);
            changed();
        });
        show(sketch);
    }
    void clear(int sketch) {
        references.clear();
        begin(sketch);
    }
    void show(int sketch) {
        const bool several = viewport->sketchAreaCount(sketch) > 1;
        text->setText(references.isEmpty() && several ? QStringLiteral("Tutto il profilo. Clicca un'area nella vista per usare solo quella.")
                                                      : viewport->sketchAreasText(sketch, references));
        all->setVisible(!references.isEmpty());
    }
};

bool extrusionDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                            const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::Extrusion;
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("extrusion"), {QStringLiteral("Estrusione"), QStringLiteral("Modifica estrusione")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *diagram = new FeatureOperationDiagram(FeatureOperationDiagram::Extrusion, &dialog);
    form->addRow(diagram);
    auto *extentBox = new QComboBox(&dialog);
    extentBox->setObjectName(QStringLiteral("extrusionExtent"));
    extentBox->addItems({QStringLiteral("Distanza"), QStringLiteral("Fino a un punto"), QStringLiteral("Fino a uno spigolo"),
                         QStringLiteral("Fino a una faccia o a un piano"), QStringLiteral("Fino al prossimo corpo")});
    extentBox->setCurrentIndex(qBound(0, definition.extent, 4));
    auto *directionBox = new QComboBox(&dialog);
    directionBox->setObjectName(QStringLiteral("extrusionNextBodyDirection"));
    directionBox->addItems({QStringLiteral("Positivo (normale dello schizzo)"), QStringLiteral("Invertito")});
    directionBox->setCurrentIndex(std::signbit(definition.distance) ? 1 : 0);
    directionBox->setToolTip(QStringLiteral("Arresta il profilo sulle prime superfici incontrate nel verso scelto. "
                                           "Richiede un profilo chiuso, un solo verso e un risultato solido."));
    auto *distanceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    distanceBox->setObjectName(QStringLiteral("extrusionDistance"));
    distanceBox->setDecimals(6);
    distanceBox->setRange(0.0, 100000.0);
    distanceBox->setAbsoluteInput(true);
    distanceBox->setValue(std::abs(definition.distance));
    // Versi: uno solo, simmetrica (meta' per parte del piano dello schizzo) o
    // due versi con la seconda distanza dall'altra parte.
    auto *sidesBox = new QComboBox(&dialog);
    sidesBox->setObjectName(QStringLiteral("extrusionSides"));
    sidesBox->addItems({QStringLiteral("Un verso"), QStringLiteral("Simmetrica"), QStringLiteral("Due versi")});
    sidesBox->setCurrentIndex(qBound(0, definition.extrudeSides, 2));
    sidesBox->setToolTip(QStringLiteral("Simmetrica: la distanza in tutto, meta' per parte dello schizzo (solo con la fine a distanza).\n"
                                        "Due versi: la fine scelta da una parte e la seconda distanza dall'altra."));
    auto *distance2Box = new ForgeCad::ExpressionSpinBox(&dialog);
    distance2Box->setObjectName(QStringLiteral("extrusionDistance2"));
    distance2Box->setDecimals(6);
    distance2Box->setRange(0.0, 100000.0);
    distance2Box->setAbsoluteInput(true);
    distance2Box->setValue(std::abs(definition.distance2));
    distance2Box->setToolTip(QStringLiteral("Distanza nel verso opposto alla prima (positiva)."));
    auto *flipButton = new QPushButton(ForgeCad::commandIcon(QStringLiteral("reverseDirection")), QStringLiteral("Inverti il verso"), &dialog);
    flipButton->setObjectName(QStringLiteral("extrusionReverse"));
    flipButton->setCheckable(true);
    flipButton->setChecked(std::signbit(definition.distance));
    flipButton->setToolTip(QStringLiteral("Estrude dall'altra parte del piano dello schizzo"));
    // Come nei raccordi: l'anteprima si calcola con Invio, non a ogni carattere.
    distanceBox->setKeyboardTracking(false);
    distance2Box->setKeyboardTracking(false);
    auto *refButton = new QPushButton(&dialog);
    refButton->setObjectName(QStringLiteral("extrusionExtentReference"));
    refButton->setToolTip(QStringLiteral("Scegli nella vista"));
    ResultOperation operation(dialog, definition, replaced,
                              viewport->sketches().value(definition.sketchIndex).plane == kFacePlane ? 1 : 0);
    auto *surfaceBox = new QCheckBox(QStringLiteral("Solo superficie (senza base e coperchio)"), &dialog);
    surfaceBox->setObjectName(QStringLiteral("extrusionSurface"));
    surfaceBox->setChecked(definition.extrudeSurface);
    surfaceBox->setToolTip(QStringLiteral("Una lamina: un contorno chiuso diventa un tubo aperto alle estremita', un profilo aperto una superficie; "
                                          "non si fonde con i solidi"));
    auto *autoBox = new QCheckBox(QStringLiteral("Automatico: i solidi che hanno punti in comune con l'estrusione"), &dialog);
    autoBox->setChecked(definition.mergeAuto);
    auto *bodyList = new QListWidget(&dialog);
    bodyList->setMinimumHeight(110);
    BodyPicker picker(dialog, viewport, replaced, fillMergeBodyList(bodyList, viewport, replaced, definition.mergeBodies), nullptr, bodyList);
    QWidget *bodyRow = picker.row(bodyList);
    SketchAreaChoice areas(dialog, viewport, definition.sketchRegions);
    form->addRow(QStringLiteral("Aree:"), areas.row);
    form->addRow(QStringLiteral("Versi:"), sidesBox);
    form->addRow(QStringLiteral("Fine:"), extentBox);
    form->addRow(QStringLiteral("Direzione:"), directionBox);
    form->addRow(QStringLiteral("Distanza:"), distanceBox);
    form->addRow(QStringLiteral("Fino a:"), refButton);
    form->addRow(QStringLiteral("Secondo verso:"), distance2Box);
    form->addRow(QString(), flipButton);
    form->addRow(QString(), surfaceBox);
    form->addRow(QStringLiteral("Risultato:"), operation.box);
    form->addRow(QString(), operation.automatic);
    form->addRow(QString(), autoBox);
    form->addRow(QStringLiteral("Solidi:"), bodyRow);
    auto *status = new FunctionMessage(&dialog);
    status->setObjectName(QStringLiteral("extrusionStatus"));
    status->setMinimumWidth(280);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;
    const bool initiallyReversed = flipButton->isChecked();
    bool picking = false;
    const auto roles = [&] {
        const int extent = extentBox->currentIndex();
        return extent == 1 ? int(ForgeCad::DatumRolePoint)
             : extent == 2 ? int(ForgeCad::DatumRoleLine | ForgeCad::DatumRoleCurve)
                           : int(ForgeCad::DatumRolePlane | ForgeCad::DatumRoleFace);
    };
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.sketchRegions = areas.references;
        d.extent = extentBox->currentIndex();
        double magnitude = distanceBox->value();
        if (d.extent == 4) {
            if (magnitude == 0.0) magnitude = 1.0;
            d.extentRef = GeometryRef();
        }
        d.distance = flipButton->isChecked() ? -magnitude : magnitude;
        d.extrudeSides = sidesBox->currentIndex();
        d.distance2 = distance2Box->value();
        // La superficie non si fonde con i solidi.
        d.extrudeSurface = surfaceBox->isChecked();
        d.mergeAuto = autoBox->isChecked();
        if (d.extrudeSurface) d.mergeOperation = 0;
        else operation.apply(d);
        d.mergeBodies.clear();
        for (int row = 0; row < bodyList->count() && !d.extrudeSurface; ++row)
            if (bodyList->item(row)->checkState() == Qt::Checked) d.mergeBodies.append(bodyList->item(row)->data(Qt::UserRole).toInt());
        return d;
    };
    std::function<void()> refresh;
    refresh = [&] {
        const int extent = extentBox->currentIndex();
        const bool nextBody = extent == 4, referenceExtent = extent > 0 && extent < 4;
        // L'illustrazione della distanza non descrive il limite automatico;
        // lascia visibile subito il verso anche nei pannelli compatti.
        form->setRowVisible(diagram, !nextBody);
        if (nextBody) {
            const QSignalBlocker sidesBlock(sidesBox), surfaceBlock(surfaceBox);
            sidesBox->setCurrentIndex(0);
            surfaceBox->setChecked(false);
        }
        // La simmetrica vale solo con la fine a distanza.
        if (auto *model = qobject_cast<QStandardItemModel *>(sidesBox->model())) {
            if (QStandardItem *item = model->item(1)) item->setEnabled(extent == 0);
            if (QStandardItem *item = model->item(2)) item->setEnabled(!nextBody);
        }
        if (referenceExtent && sidesBox->currentIndex() == 1) {
            const QSignalBlocker block(sidesBox);
            sidesBox->setCurrentIndex(2);
        }
        const int sides = sidesBox->currentIndex();
        form->setRowVisible(distanceBox, extent == 0);
        form->setRowVisible(directionBox, nextBody);
        form->setRowVisible(refButton, referenceExtent);
        form->setRowVisible(distance2Box, sides == 2);
        form->setRowVisible(flipButton, !nextBody);
        surfaceBox->setEnabled(!nextBody);
        if (auto *label = qobject_cast<QLabel *>(form->labelForField(distanceBox)))
            label->setText(sides == 1 ? QStringLiteral("Distanza totale:") : QStringLiteral("Distanza:"));
        // La simmetrica non ha verso; con la fine "fino a" lo decide il riferimento.
        flipButton->setEnabled(extent == 0 && sides != 1);
        flipButton->setText(flipButton->isEnabled() && flipButton->isChecked()
            ? QStringLiteral("Verso invertito") : QStringLiteral("Inverti il verso"));
        operation.refresh(flipButton->isChecked() != initiallyReversed);
        operation.box->setEnabled(!surfaceBox->isChecked());
        operation.automatic->setEnabled(!surfaceBox->isChecked());
        // In automatico i solidi li trova la costruzione.
        const bool merge = !surfaceBox->isChecked() && !operation.isAutomatic() && operation.box->currentIndex() != 0;
        form->setRowVisible(autoBox, merge);
        form->setRowVisible(bodyRow, merge);
        bodyRow->setEnabled(!autoBox->isChecked());
        if (!merge || autoBox->isChecked()) picker.stop();
        QString text = definition.extentRef.kind >= 0 ? ForgeCad::geometryRefText(definition.extentRef, viewport->sketches(), viewport->extrusions())
                                                      : QStringLiteral("(da scegliere)");
        if (picking) text = QStringLiteral("▶ ") + text + QStringLiteral("  - clicca nella vista");
        refButton->setText(text);
        if (!picker.active()) dialog.setActiveStep(picking ? refButton : nullptr, QStringLiteral("Limite estrusione"));
        viewport->setReferenceMarks(referenceExtent && definition.extentRef.kind >= 0 ? QVector<GeometryRef>{definition.extentRef} : QVector<GeometryRef>());
        if (picking) setStatus(QStringLiteral("Clicca nella vista il riferimento (Esc nella vista: annulla la scelta)."), false);
        else if (picker.active()) setStatus(picker.hint(), false);
        else if (referenceExtent && definition.extentRef.kind < 0) setStatus(QStringLiteral("Scegli nella vista dove finisce l'estrusione."), false);
        else if (nextBody) setStatus(QStringLiteral("Arresto sulle prime superfici incontrate nel verso selezionato."), false);
        else setStatus(QString(), false);
        ExtrusionObject d = current();
        if (extent == 0 && !picking && !picker.active()) {
            viewport->setFeatureHandle(d, [&](double value) {
                const QSignalBlocker blocker(distanceBox);
                distanceBox->setValue(std::abs(value));
                if (sidesBox->currentIndex() != 1) flipButton->setChecked(std::signbit(value));
                refresh();
            });
        } else viewport->clearFeatureHandle();
        if (referenceExtent && d.extentRef.kind < 0) {
            viewport->clearPreview();
            scope->label->setText(QStringLiteral("seleziona il riferimento di fine estrusione"));
            return;
        }
        scope->request(viewport->withMergeCandidates(d, replaced >= 0 ? replaced : int(bodies.size())));
    };
    picker.changed = refresh;
    picker.message = setStatus;
    picker.starting = [&] { picking = false; viewport->clearFeatureHandle(); };
    const auto pick = [&] {
        picker.stop();
        picking = true;
        const QString error = viewport->beginReferencePick(roles(), replaced);
        if (!error.isEmpty()) {
            picking = false;
            setStatus(error, true);
            return;
        }
        refresh();
    };
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            if (picker.handle(picked, ref)) return;
            if (picked && picking) {
                if (ForgeCad::geometryRefRoles(ref, viewport->sketches()) & roles()) definition.extentRef = ref;
                else setStatus(QStringLiteral("Questo riferimento non va bene qui."), true);
            }
            picking = false;
            refresh();
        });
    };
    QObject::connect(refButton, &QPushButton::clicked, &dialog, pick);
    QObject::connect(extentBox, &QComboBox::currentIndexChanged, &dialog, [&](int extent) {
        if (picking) viewport->cancelReferencePick();
        picking = false;
        // Il riferimento che non vale per la fine nuova si sceglie di nuovo.
        if (extent == 4) {
            const QSignalBlocker directionBlock(directionBox);
            directionBox->setCurrentIndex(flipButton->isChecked() ? 1 : 0);
        } else if (definition.extentRef.kind >= 0 && !(ForgeCad::geometryRefRoles(definition.extentRef, viewport->sketches()) & roles())) definition.extentRef = GeometryRef();
        refresh();
        if (extent > 0 && extent < 4 && definition.extentRef.kind < 0) pick();
    });
    QObject::connect(directionBox, &QComboBox::currentIndexChanged, &dialog, [&](int direction) {
        flipButton->setChecked(direction == 1);
        refresh();
    });
    QObject::connect(areas.all, &QPushButton::clicked, &dialog, [&] {
        areas.clear(definition.sketchIndex);
        refresh();
    });
    operation.connect(dialog, refresh);
    QObject::connect(surfaceBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(autoBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(bodyList, &QListWidget::itemChanged, &dialog, [&] {
        if (!picker.handling()) refresh();
    });
    QObject::connect(sidesBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(flipButton, &QPushButton::clicked, &dialog, [&] {
        const QSignalBlocker first(distanceBox), second(distance2Box);
        distanceBox->interpretText();
        distance2Box->interpretText();
        refresh();
    });
    QObject::connect(distanceBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(distance2Box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    distanceBox->onReturn = refresh;
    distance2Box->onReturn = refresh;
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        // Il valore scritto e non ancora confermato con Invio vale comunque.
        distanceBox->interpretText();
        distance2Box->interpretText();
        const ExtrusionObject d = current();
        if (d.extrudeSides == 2 && !(d.distance2 > 1e-7))
            return QStringLiteral("La distanza nel secondo verso deve essere positiva.");
        if (d.extent > 0 && d.extent < 4 && d.extentRef.kind < 0)
            return QStringLiteral("Scegli prima nella vista dove finisce l'estrusione.");
        if (d.mergeOperation != 0 && !d.mergeAuto && d.mergeBodies.isEmpty())
            return QStringLiteral("Spunta almeno un solido (o scegli Automatico).");
        return apply(d);
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        scope->finished = [&] { operation.showResult(viewport->previewMergeOperation()); };
        installPicker();
        areas.changed = refresh;
        areas.begin(definition.sketchIndex);
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    viewport->clearFeatureHandle();
    scope.reset();
    return accepted;
}

static bool assemblyDialog(QMainWindow *window, CadViewport *viewport, int replaced, ExtrusionObject definition,
                           const std::function<QString(const ExtrusionObject &)> &apply) {
    using namespace ForgeCad;
    auto &mate = definition.move.mate;
    mate.legacyDirect = false;
    AssemblyFreedom freedom;
    const auto &mode = mateMode(mate.kind);
    const auto candidates = viewport->resultBodiesBefore(replaced);
    if (candidates.isEmpty()) {
        QMessageBox::information(window, mode.name, "Crea o importa prima il componente mobile.");
        return false;
    }
    const int owner = replaced < 0 ? int(viewport->extrusions().size()) : replaced;
    mate.refs.resize(mode.roles.size());
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity("assembly");
    setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle("Assieme · " + mode.name);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    form->addRow(wrappedNote(mode.hint, &dialog));
    QVector<QPushButton *> picks;
    for (const auto &label : mode.labels) {
        auto *button = new QPushButton(&dialog);
        button->setAutoDefault(false);
        form->addRow(label, button);
        picks.append(button);
    }
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    std::unique_ptr<PreviewScope> preview;
    int picking = -1;
    const auto validate = [&]() -> QString {
        if (picking >= 0) return "Seleziona nella vista · " + mode.labels[picking];
        for (int i = 0; i < mate.refs.size(); ++i)
            if (mate.refs[i].kind < 0) return "Seleziona · " + mode.labels[i];
        Kernel::Transform3 pose;
        QString why;
        if (!solveAssembly(mate, definition.firstBody, owner, viewport->sketches(), viewport->extrusions(), pose, &why, freedom))
            return why.isEmpty() ? QStringLiteral("Riferimento non valido.") : why;
        return {};
    };
    const auto refresh = [&] {
        QVector<GeometryRef> marks;
        dialog.setActiveStep(picks.value(picking), mode.labels.value(picking));
        for (int i = 0; i < picks.size(); ++i) {
            const auto &ref = mate.refs.at(i);
            if (ref.kind >= 0) marks.append(ref);
            picks[i]->setText(i == picking ? "▶ Scegli nella vista" : ref.kind < 0 ? "Seleziona…"
                                : geometryRefText(ref, viewport->sketches(), viewport->extrusions()));
        }
        viewport->setReferenceMarks(marks);
        const auto message = validate();
        status->setText(message.isEmpty() ? freedom.text() : message);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(message.isEmpty());
        if (!preview) return;
        if (message.isEmpty()) preview->request(definition);
        else {
            viewport->clearPreview();
            preview->label->clear();
        }
    };
    const auto field = [&](QString label, double &parameter, QString suffix = {}) {
        auto *box = new ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(-1e6, 1e6);
        if (!suffix.isEmpty()) {
            box->setSuffix(suffix);
            box->setLengthMeasurement(false);
        }
        if (suffix == " %") box->setRange(0, 100);
        box->setValue(parameter);
        form->addRow(label, box);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, [&, value = &parameter](double v) {
            *value = v;
            refresh();
        });
    };
    const auto kind = mate.kind;
    if (kind == MateKind::Planes || kind == MateKind::Coincident || kind == MateKind::PointPlane) field("Distanza", mate.offset);
    if (kind == MateKind::Slot) field("Posizione", mate.offset, " %");
    if (kind == MateKind::Cam || kind == MateKind::Screw) {
        field(kind == MateKind::Cam ? "Raggio" : "Scostamento iniziale", mate.offset);
        field(kind == MateKind::Cam ? "Eccentricità" : "Passo per giro", mate.lead);
        field("Rotazione", mate.angle, " °");
    }
    if (kind == MateKind::Planes || kind == MateKind::Coincident || kind == MateKind::Coaxial || kind == MateKind::Screw) {
        auto *flip = new QCheckBox((kind == MateKind::Planes || kind == MateKind::Coincident) ? "Normali opposte" : "Assi opposti", &dialog);
        flip->setChecked(mate.reverse);
        form->addRow(flip);
        QObject::connect(flip, &QCheckBox::toggled, &dialog, [&](bool on) { mate.reverse = on; refresh(); });
    }
    form->addRow(status);
    form->addRow(buttons);
    const auto start = [&](int i) {
        viewport->cancelReferencePick();
        const QString error = viewport->beginReferencePick(kind==MateKind::Coincident ? int(DatumRoleFace) : mode.roles[i], replaced);
        picking = error.isEmpty() ? i : -1;
        refresh();
        if (!error.isEmpty()) status->setText(error);
    };
    for (int i = 0; i < picks.size(); ++i)
        QObject::connect(picks[i], &QPushButton::clicked, &dialog, [&, i] { start(i); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&] {
        const auto message = validate();
        return message.isEmpty() ? apply(definition) : message;
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        preview = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            const int i = picking;
            picking = -1;
            if (!picked || i < 0) return refresh();
            if (kind==MateKind::Coincident) {
                ResolvedRef face;
                const int other=mate.refs.at(1-i).index;
                const auto &bodies=viewport->extrusions();
                if (ref.kind!=5 || !candidates.contains(ref.index) ||
                    !resolveGeometryRef(ref,owner,viewport->sketches(),bodies,face,nullptr) || !face.hasPlane ||
                    (other>=0 && other<bodies.size() && bodies.at(other).modelBodyId==bodies.at(ref.index).modelBodyId)) {
                    start(i);
                    status->setText("Seleziona una faccia planare su un componente diverso.");
                    return;
                }
            }
            if (i == 0) {
                if (ref.kind < 3 || ref.kind > 5 || !candidates.contains(ref.index)
                    || (replaced >= 0 && ref.index != definition.firstBody)) {
                    refresh();
                    status->setText("Seleziona la geometria del componente mobile.");
                    return;
                }
                definition.firstBody = ref.index;
                definition.plane = viewport->extrusions().at(ref.index).plane;
            }
            mate.refs[i] = ref;
            for (int j = 0; j < picks.size(); ++j)
                if (mate.refs.at(j).kind < 0) return start(j);
            refresh();
        });
        if (replaced < 0) {
            for (int i=0;i<mate.refs.size();++i)
                if (mate.refs.at(i).kind<0) return start(i);
        }
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    preview.reset();
    return accepted;
}

bool transformDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                            const std::function<QString(const ExtrusionObject &)> &apply) {
    if (initial.move.mate.kind != MateKind::None) return assemblyDialog(window, viewport, replaced, initial, apply);
    const QVector<int> candidates = viewport->resultBodiesBefore(replaced);
    if (candidates.isEmpty()) {
        QMessageBox::information(window, title, QStringLiteral("Nella scena non ci sono corpi da spostare."));
        return false;
    }
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::Transform;
    const bool preselected = candidates.contains(definition.firstBody);
    if (!preselected) definition.firstBody = candidates.last();
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("transform"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *bodyBox = new QComboBox(&dialog);
    for (int index : candidates) bodyBox->addItem(logicalBodyLabel(viewport, index));
    bodyBox->setCurrentIndex(int(candidates.indexOf(definition.firstBody)));
    bodyBox->setEnabled(replaced < 0);
    BodyPicker picker(dialog, viewport, replaced, candidates, bodyBox);
    const auto spin = [&dialog](double value, double lo, double hi, const QString &prefix, const QString &suffix = QString()) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setPrefix(prefix);
        box->setSuffix(suffix);
        return box;
    };
    QDoubleSpinBox *dx = spin(definition.move.translation[0], -1e6, 1e6, QStringLiteral("X ")),
                   *dy = spin(definition.move.translation[1], -1e6, 1e6, QStringLiteral("Y ")),
                   *dz = spin(definition.move.translation[2], -1e6, 1e6, QStringLiteral("Z "));
    auto *translation = new QWidget(&dialog);
    auto *row = new QHBoxLayout(translation);
    row->setContentsMargins(0, 0, 0, 0);
    for (QDoubleSpinBox *box : {dx, dy, dz}) row->addWidget(box);
    QDoubleSpinBox *angleBox = spin(definition.move.angle, -360.0, 360.0, QString(), QStringLiteral(" °"));
    auto *axisButton = new QPushButton(&dialog);
    axisButton->setToolTip(QStringLiteral("Scegli nella vista una retta: asse, spigolo, faccia cilindrica, segmento"));
    auto *copyBox = new QCheckBox(QStringLiteral("Copia (il corpo di partenza resta)"), &dialog);
    copyBox->setChecked(definition.move.copy);
    form->addRow(QStringLiteral("Corpo:"), picker.row(bodyBox));
    form->addRow(QStringLiteral("Traslazione:"), translation);
    form->addRow(QStringLiteral("Rotazione:"), angleBox);
    form->addRow(QStringLiteral("Asse:"), axisButton);
    form->addRow(QString(), copyBox);
    form->addRow(wrappedNote(QStringLiteral("Prima la rotazione attorno all'asse (verso destrorso), poi la traslazione."), &dialog));
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;
    bool picking = false;
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.firstBody = candidates.at(bodyBox->currentIndex());
        d.move.translation[0] = dx->value();
        d.move.translation[1] = dy->value();
        d.move.translation[2] = dz->value();
        d.move.angle = angleBox->value();
        d.move.copy = copyBox->isChecked();
        return d;
    };
    const auto refresh = [&] {
        QString text = ForgeCad::geometryRefText(definition.move.axis, viewport->sketches(), viewport->extrusions());
        if (picking) text = QStringLiteral("▶ ") + text + QStringLiteral("  - clicca nella vista");
        axisButton->setText(text);
        if (!picker.active()) dialog.setActiveStep(picking ? axisButton : nullptr, QStringLiteral("Asse"));
        viewport->setReferenceMarks(std::fabs(angleBox->value()) > 0.0 ? QVector<GeometryRef>{definition.move.axis} : QVector<GeometryRef>());
        setStatus(picking ? QStringLiteral("Clicca nella vista la retta dell'asse (Esc nella vista: annulla la scelta).")
                          : picker.active() ? picker.hint() : QString(), false);
        if (picker.waiting()) {
            scope->label->setText(picker.hint());
            viewport->clearPreview();
            return;
        }
        scope->request(current());
    };
    picker.changed = refresh;
    picker.message = setStatus;
    picker.starting = [&] { picking = false; };
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            if (picker.handle(picked, ref)) return;
            if (picked && picking) {
                if (ForgeCad::geometryRefRoles(ref, viewport->sketches()) & ForgeCad::DatumRoleLine) definition.move.axis = ref;
                else setStatus(QStringLiteral("Serve una retta."), true);
            }
            picking = false;
            refresh();
        });
    };
    QObject::connect(axisButton, &QPushButton::clicked, &dialog, [&] {
        picker.stop();
        picking = true;
        const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleLine, replaced);
        if (!error.isEmpty()) {
            picking = false;
            setStatus(error, true);
            return;
        }
        refresh();
    });
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(copyBox, &QCheckBox::toggled, &dialog, refresh);
    for (QDoubleSpinBox *box : {dx, dy, dz, angleBox}) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        return picker.waiting() ? picker.hint() : apply(current());
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        installPicker();
        if (replaced < 0 && !preselected) picker.start(true);
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    scope.reset();
    return accepted;
}

QVector<ThreadChoice> threadChoices(int standard) {
    switch (standard) {
    // Serie grossa M1–M68 (Accu); passi fini comuni (Walter, compendio filettatura 2024).
    case 0: return {
        {"M1 x 0,25",1,0.25},
        {"M1,1 x 0,25",1.1,0.25},
        {"M1,2 x 0,25",1.2,0.25},
        {"M1,4 x 0,3",1.4,0.3},
        {"M1,6 x 0,35",1.6,0.35},
        {"M1,8 x 0,35",1.8,0.35},
        {"M2 x 0,4",2,0.4},
        {"M2,2 x 0,45",2.2,0.45},
        {"M2,5 x 0,45",2.5,0.45},
        {"M3 x 0,5",3,0.5},
        {"M3,5 x 0,6",3.5,0.6},
        {"M4 x 0,7",4,0.7},
        {"M4 x 0,5",4,0.5},
        {"M4,5 x 0,75",4.5,0.75},
        {"M5 x 0,8",5,0.8},
        {"M5 x 0,5",5,0.5},
        {"M6 x 1",6,1},
        {"M6 x 0,75",6,0.75},
        {"M6 x 0,5",6,0.5},
        {"M7 x 1",7,1},
        {"M7 x 0,75",7,0.75},
        {"M8 x 1,25",8,1.25},
        {"M8 x 1",8,1},
        {"M8 x 0,75",8,0.75},
        {"M9 x 1,25",9,1.25},
        {"M10 x 1,5",10,1.5},
        {"M10 x 1,25",10,1.25},
        {"M10 x 1",10,1},
        {"M10 x 0,75",10,0.75},
        {"M11 x 1,5",11,1.5},
        {"M12 x 1,75",12,1.75},
        {"M12 x 1,5",12,1.5},
        {"M12 x 1,25",12,1.25},
        {"M12 x 1",12,1},
        {"M14 x 2",14,2},
        {"M14 x 1,5",14,1.5},
        {"M14 x 1",14,1},
        {"M16 x 2",16,2},
        {"M16 x 1,5",16,1.5},
        {"M16 x 1",16,1},
        {"M18 x 2,5",18,2.5},
        {"M18 x 1,5",18,1.5},
        {"M18 x 1",18,1},
        {"M20 x 2,5",20,2.5},
        {"M20 x 2",20,2},
        {"M20 x 1,5",20,1.5},
        {"M22 x 2,5",22,2.5},
        {"M22 x 1,5",22,1.5},
        {"M24 x 3",24,3},
        {"M27 x 3",27,3},
        {"M30 x 3,5",30,3.5},
        {"M33 x 3,5",33,3.5},
        {"M36 x 4",36,4},
        {"M39 x 4",39,4},
        {"M42 x 4,5",42,4.5},
        {"M45 x 4,5",45,4.5},
        {"M48 x 5",48,5},
        {"M52 x 5",52,5},
        {"M56 x 5,5",56,5.5},
        {"M60 x 5,5",60,5.5},
        {"M64 x 6",64,6},
        {"M68 x 6",68,6}
    };
    case 1: return {{"1/4-20 UNC",6.35,25.4/20},{"5/16-18 UNC",7.9375,25.4/18},{"3/8-16 UNC",9.525,25.4/16},{"1/2-13 UNC",12.7,25.4/13},{"5/8-11 UNC",15.875,25.4/11},{"3/4-10 UNC",19.05,2.54},{"1-8 UNC",25.4,3.175}};
    case 2: return {{"1/4-28 UNF",6.35,25.4/28},{"5/16-24 UNF",7.9375,25.4/24},{"3/8-24 UNF",9.525,25.4/24},{"1/2-20 UNF",12.7,1.27},{"5/8-18 UNF",15.875,25.4/18},{"3/4-16 UNF",19.05,25.4/16},{"1-12 UNF",25.4,25.4/12}};
    case 3: case 4: return {{"G/R 1/8 - 28",9.728,25.4/28},{"G/R 1/4 - 19",13.157,25.4/19},{"G/R 3/8 - 19",16.662,25.4/19},{"G/R 1/2 - 14",20.955,25.4/14},{"G/R 3/4 - 14",26.441,25.4/14},{"G/R 1 - 11",33.249,25.4/11}};
    case 5: return {{"NPT 1/8 - 27",10.287,25.4/27},{"NPT 1/4 - 18",13.716,25.4/18},{"NPT 3/8 - 18",17.145,25.4/18},{"NPT 1/2 - 14",21.336,25.4/14},{"NPT 3/4 - 14",26.670,25.4/14},{"NPT 1 - 11,5",33.401,25.4/11.5}};
    case 6: return {{"Tr 8 x 1,5",8,1.5},{"Tr 10 x 2",10,2},{"Tr 12 x 3",12,3},{"Tr 16 x 4",16,4},{"Tr 20 x 4",20,4},{"Tr 24 x 5",24,5},{"Tr 30 x 6",30,6}};
    default: return {{"ACME 1/4-16",6.35,25.4/16},{"ACME 1/2-10",12.7,2.54},{"ACME 3/4-6",19.05,25.4/6},{"ACME 1-5",25.4,25.4/5},{"ACME 1 1/2-4",38.1,6.35}};
    }
}

bool threadDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced,
                         const ExtrusionObject &initial, const std::function<QString(const ExtrusionObject &)> &apply) {
    QVector<int> candidates = viewport->resultBodiesBefore(replaced);
    if (initial.firstBody >= 0 && (replaced < 0 || initial.firstBody < replaced) && !candidates.contains(initial.firstBody)) candidates.append(initial.firstBody);
    std::sort(candidates.begin(), candidates.end());
    if (candidates.isEmpty()) {
        QMessageBox::information(window, title, QStringLiteral("Nella scena non ci sono solidi da filettare."));
        return false;
    }
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::Thread;
    int selected = candidates.indexOf(definition.firstBody);
    if (selected < 0) selected = candidates.size() - 1, definition.firstBody = candidates.at(selected);

    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("thread"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *diagram = new ThreadDiagram(&dialog);
    auto *through = new QCheckBox(QStringLiteral("Foro passante"), &dialog);
    through->setObjectName(QStringLiteral("threadThrough"));
    through->setChecked(definition.thread.throughHole);
    auto *hole = new ForgeCad::ExpressionSpinBox(&dialog);
    hole->setObjectName(QStringLiteral("threadHoleDepth"));
    hole->setDecimals(6);
    hole->setRange(0.001,1e6);
    hole->setKeyboardTracking(false);
    hole->setToolTip(QStringLiteral("Profondità della parte cilindrica, esclusa la punta."));
    auto *tip = new ForgeCad::ExpressionSpinBox(&dialog);
    tip->setObjectName(QStringLiteral("threadTipAngle"));
    tip->setLengthMeasurement(false);
    tip->setSuffix(QStringLiteral(" °"));
    tip->setRange(1,180);
    tip->setValue(definition.thread.tipAngle);
    tip->setKeyboardTracking(false);
    tip->setToolTip(QStringLiteral("Angolo incluso della punta. Usa 180° per il fondo piano."));
    auto *bodyBox = new QComboBox(&dialog);
    for (int index : candidates) bodyBox->addItem(logicalBodyLabel(viewport, index));
    bodyBox->setCurrentIndex(selected);
    bodyBox->setEnabled(replaced < 0);
    const int owner = replaced < 0 ? int(viewport->extrusions().size()) : replaced;
    auto *pointSketch = new QComboBox(&dialog);
    pointSketch->setObjectName(QStringLiteral("threadPointSketch"));
    pointSketch->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    pointSketch->setMinimumContentsLength(12);
    pointSketch->setToolTip(QStringLiteral("Tutti i punti dello schizzo seguono aggiunte, spostamenti ed eliminazioni."));
    pointSketch->addItem(QStringLiteral("Punti singoli"),-1);
    const bool savedSketch = ForgeCad::wholeThreadSketch(initial.thread);
    const auto selection = viewport->selection();
    const int preferred = savedSketch
        ? ForgeCad::sketchReferenceSourceIndex(initial.thread.centers.first().source,viewport->sketches(),viewport->extrusions())
        : replaced < 0 && selection.kind == SceneObjectKind::Sketch && initial.thread.face.subshape < 0 ? selection.index : -1;
    const auto steps = viewport->storyboard();
    const int stop = replaced < 0 ? viewport->storyboardPosition() : viewport->storyboardIndex(false,replaced);
    for (int pos = 0; pos < stop && pos < steps.size(); ++pos) {
        if (!steps.at(pos).sketch) continue;
        const int i = steps.at(pos).index;
        const auto &sketch = viewport->sketches().at(i);
        const int count = ForgeCad::threadSketchPointCount(sketch);
        if (!count && !(savedSketch && preferred == i)) continue;
        const auto name = sketch.name.isEmpty() ? QStringLiteral("Schizzo %1").arg(i+1) : sketch.name;
        pointSketch->addItem(QStringLiteral("Tutti i punti · %1 (%2)").arg(name).arg(count),i);
        pointSketch->setItemData(pointSketch->count()-1,name,Qt::ToolTipRole);
    }
    int chosenSketch = pointSketch->findData(preferred);
    if (savedSketch && chosenSketch <= 0) {
        pointSketch->addItem(QStringLiteral("Schizzo non disponibile"),-2);
        chosenSketch = pointSketch->count()-1;
    }
    pointSketch->setCurrentIndex(qMax(0,chosenSketch));
    const auto whole = [&] { return pointSketch->currentIndex() > 0; };
    ThreadCenter sketchSource;
    QString sketchError;
    auto *faceButton = new QPushButton(QStringLiteral("Scegli punto o cilindro…"), &dialog);
    configurePickStep(faceButton);
    faceButton->setObjectName(QStringLiteral("threadSelect"));
    auto *centerList = new QListWidget(&dialog);
    centerList->setObjectName(QStringLiteral("threadCenters"));
    centerList->setMaximumHeight(94);
    centerList->setMinimumHeight(52);
    auto *actions = new QWidget(&dialog);
    auto *actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0,0,0,0);
    auto *replace = new QPushButton(QStringLiteral("Sostituisci"), actions);
    replace->setObjectName(QStringLiteral("threadReplace"));
    auto *remove = new QPushButton(QStringLiteral("Rimuovi"), actions);
    remove->setObjectName(QStringLiteral("threadRemove"));
    actionLayout->addWidget(replace);
    actionLayout->addWidget(remove);
    auto *faceInfoLabel = new QLabel(&dialog); faceInfoLabel->setWordWrap(true);
    auto *standardBox = new QComboBox(&dialog);
    standardBox->addItems({QStringLiteral("ISO metrico M (60°)"), QStringLiteral("Unified UNC (60°)"), QStringLiteral("Unified UNF (60°)"),
                           QStringLiteral("BSPP / G cilindrico (55°)"), QStringLiteral("BSPT / R conico (55°)"), QStringLiteral("NPT conico (60°)"),
                           QStringLiteral("ISO trapezoidale Tr (30°)"), QStringLiteral("ACME (29°)")});
    standardBox->setCurrentIndex(qBound(0, definition.thread.standard, 7));
    auto *sizeBox = new QComboBox(&dialog);
    sizeBox->setObjectName(QStringLiteral("threadSize"));
    sizeBox->setMaxVisibleItems(15);
    auto *pitchBox = new ForgeCad::ExpressionSpinBox(&dialog);
    pitchBox->setDecimals(6); pitchBox->setRange(0.01, 100.0); pitchBox->setValue(definition.thread.pitch); pitchBox->setKeyboardTracking(false);
    pitchBox->setObjectName(QStringLiteral("threadPitch"));
    auto *legacy = new QCheckBox(QStringLiteral("Mantieni il profilo storico dello sweep"), &dialog);
    legacy->setChecked(definition.thread.legacySweep);
    legacy->setToolTip(QStringLiteral("Disattiva per usare i nuovi fianchi assiali rifilati alle estremità. Verifica le lavorazioni successive."));
    auto *usePilot = new QCheckBox(QStringLiteral("Imposta il preforo ISO sul foro selezionato"), &dialog);
    usePilot->setObjectName(QStringLiteral("threadPilotEnabled"));
    usePilot->setChecked(replaced < 0 || definition.thread.nominalDiameter > 0);
    auto *gradeBox = new QComboBox(&dialog);
    gradeBox->setObjectName(QStringLiteral("threadPilotClass"));
    auto *manual = new QCheckBox(QStringLiteral("Diametro manuale"), &dialog);
    manual->setObjectName(QStringLiteral("threadPilotManual"));
    manual->setChecked(definition.thread.manualPilot > 0);
    auto *pilotBox = new ForgeCad::ExpressionSpinBox(&dialog);
    pilotBox->setObjectName(QStringLiteral("threadPilotDiameter"));
    pilotBox->setDecimals(6);
    pilotBox->setSingleStep(0.01);
    pilotBox->setRange(0.000001, 1e6);
    pilotBox->setValue(definition.thread.manualPilot);
    pilotBox->setKeyboardTracking(false);
    auto *pilotNote = new QLabel(&dialog);
    pilotNote->setWordWrap(true);
    pilotNote->setObjectName(QStringLiteral("threadPilotLimits"));
    auto *lengthBox = new ForgeCad::ExpressionSpinBox(&dialog);
    lengthBox->setObjectName(QStringLiteral("threadLength"));
    lengthBox->setDecimals(6); lengthBox->setRange(0.001, 1e6); lengthBox->setKeyboardTracking(false);
    auto *handBox = new QComboBox(&dialog); handBox->addItems({QStringLiteral("Destrorsa"), QStringLiteral("Sinistrorsa")}); handBox->setCurrentIndex(definition.thread.leftHanded ? 1 : 0);
    auto *reverseBox = new QCheckBox(QStringLiteral("Parti dall'altra estremita' della faccia"), &dialog); reverseBox->setChecked(definition.thread.reverse);
    auto *status = new FunctionMessage(&dialog);
    status->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    form->addRow(diagram);
    form->addRow(QStringLiteral("Corpo:"), bodyBox);
    form->addRow(QStringLiteral("Centri:"), pointSketch);
    form->addRow(QStringLiteral("Posizione:"), faceButton);
    form->addRow(centerList);
    form->addRow(actions);
    form->addRow(faceInfoLabel);
    form->addRow(QStringLiteral("Standard:"), standardBox);
    form->addRow(QStringLiteral("Misura nominale:"), sizeBox);
    form->addRow(QStringLiteral("Passo:"), pitchBox);
    form->addRow(legacy);
    form->addRow(usePilot);
    form->addRow(QStringLiteral("Classe D1:"), gradeBox);
    form->addRow(manual);
    form->addRow(QStringLiteral("Ø preforo:"), pilotBox);
    form->addRow(pilotNote);
    form->addRow(through);
    form->addRow(QStringLiteral("Profondità foro:"), hole);
    form->addRow(QStringLiteral("Profondità filetto:"), lengthBox);
    form->addRow(QStringLiteral("Angolo punta:"), tip);
    form->addRow(QStringLiteral("Verso:"), handBox);
    form->addRow(reverseBox);
    form->addRow(wrappedNote(QStringLiteral("Profilo nominale semplificato. La classe del preforo riguarda solo il diametro minore D1. Verifica la punta e le tolleranze di lavorazione."), &dialog));
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;

    ForgeCad::ThreadFaceInfo faceInfo;
    bool faceValid = false, picking = false, initializing = true;
    const auto setStatus = [status](const QString &text, bool error) { setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information); status->setText(text); };
    auto &centers = definition.thread.centers;
    int replacing = -1;
    const auto fmt = [&](double value) { return ForgeCad::formatLength(value,4,true,&dialog); };
    const auto listCenters = [&](int selected) {
        const QSignalBlocker block(centerList);
        centerList->clear();
        for (int i = 0; i < centers.size(); ++i) {
            const auto &c = centers.at(i);
            const auto &r = c.source;
            const auto &pt = r.point;
            const auto type = r.kind == 6 ? QStringLiteral("Punto") : r.kind == 10 ? QStringLiteral("Nodo 3D")
                : r.kind != 7 ? QStringLiteral("Libero") : c.second.kind >= 0 ? QStringLiteral("Intersezione") : QStringLiteral("Punto medio");
            auto *item = new QListWidgetItem(QStringLiteral("%1 · %2   X %3   Y %4   Z %5")
                .arg(i+1).arg(type,fmt(pt.x),fmt(pt.y),fmt(pt.z)),centerList);
            if (r.kind >= 0) item->setToolTip(ForgeCad::geometryRefText(r,viewport->sketches(),viewport->extrusions()));
        }
        centerList->setCurrentRow(std::min(selected,int(centers.size())-1));
    };
    const auto readFace = [&](bool resetDepth = true) {
        faceValid = false;
        const int body = candidates.at(bodyBox->currentIndex());
        const ForgeCad::ForgeBody &shape = viewport->extrusions().at(body).forgeBody;
        QString error;
        faceInfo = {};
        if (shape && (definition.thread.face.subshape >= 0 || !definition.thread.face.name.isEmpty() || (replaced >= 0 && initializing)))
            faceValid = ForgeCad::forgeThreadFaceInfo(*shape, definition.thread.face, faceInfo, &error);
        if (faceValid && faceInfo.planar) {
            if (centers.isEmpty() && !whole()) {
                // Il formato 103 ha solo le coordinate del centro.
                ThreadCenter fixed;
                fixed.source.point = definition.thread.face;
                centers.append(fixed);
            }
            faceInfoLabel->setText(centers.isEmpty() ? QStringLiteral("Nessun foro attivo")
                : centers.size() == 1 ? QStringLiteral("Spessore %1").arg(fmt(faceInfo.length))
                : QStringLiteral("%1 centri · Spessore al primo centro %2").arg(centers.size()).arg(fmt(faceInfo.length)));
            const QSignalBlocker block(standardBox);
            standardBox->setCurrentIndex(0);
            if (!resetDepth) return error;
            const double initialDepth = definition.thread.holeDepth > 0 ? definition.thread.holeDepth : std::min(16.,faceInfo.length*.65);
            hole->setValue(initialDepth);
            lengthBox->setMaximum(1e6);
            lengthBox->setValue(definition.thread.length > 0 ? definition.thread.length : initialDepth*.75);
        } else if (faceValid) {
            faceInfoLabel->setText(QStringLiteral("%1 • diametro %2 • lunghezza disponibile %3%4")
                                   .arg(faceInfo.internal ? QStringLiteral("Foro interno") : QStringLiteral("Albero esterno"),
                                        ForgeCad::formatLength(faceInfo.diameter, 6, true, &dialog), ForgeCad::formatLength(faceInfo.length, 6, true, &dialog),
                                        faceInfo.conical ? QStringLiteral(" • conica") : QString()));
            lengthBox->setMaximum(qMax(0.001, faceInfo.length));
            if (initializing || replaced < 0 || lengthBox->value() > faceInfo.length) lengthBox->setValue(definition.thread.length > 0.0 ? qMin(definition.thread.length, faceInfo.length) : faceInfo.length);
        } else faceInfoLabel->setText(QStringLiteral("Scegli un punto su una faccia piana per forare, oppure una superficie cilindrica o conica."));
        return error;
    };
    const auto populateSizes = [&] {
        const QVector<ThreadChoice> choices = threadChoices(standardBox->currentIndex());
        const QSignalBlocker blocker(sizeBox);
        sizeBox->clear();
        int best = 0, exact = -1; double delta = std::numeric_limits<double>::max();
        for (int k = 0; k < choices.size(); ++k) {
            const ThreadChoice &choice = choices.at(k);
            sizeBox->addItem(QString::fromLatin1(choice.name), choice.pitch);
            sizeBox->setItemData(k, choice.diameter, Qt::UserRole + 1);
            // Per il foro confronta la misura del preforo, non il diametro maggiore.
            const bool hole = faceValid && faceInfo.internal && standardBox->currentIndex() == 0;
            const double target = hole ? choice.diameter - choice.pitch : choice.diameter;
            const double d = faceValid && faceInfo.planar ? std::abs(choice.diameter - 6.) : faceValid ? std::fabs(target - faceInfo.diameter) : double(k);
            if (!definition.thread.designation.isEmpty() && QString::fromLatin1(choice.name) == definition.thread.designation) exact = k;
            if (d < delta) best = k, delta = d;
        }
        if (exact >= 0) best = exact;
        sizeBox->setCurrentIndex(best);
        if (initializing && replaced >= 0 && definition.thread.pitch > 0.0) pitchBox->setValue(definition.thread.pitch);
        else if (!choices.isEmpty()) pitchBox->setValue(choices.at(best).pitch);
    };
    const auto supportsPilot = [&] {
        return faceValid && faceInfo.internal && !faceInfo.conical && standardBox->currentIndex() == 0;
    };
    const auto nominal = [&] { return sizeBox->currentData(Qt::UserRole + 1).toDouble(); };
    const auto drilling = [&] { return faceValid && faceInfo.planar; };
    int requestedGrade = definition.thread.pilotClass;
    const auto updatePilot = [&] {
        const bool available = supportsPilot(), active = available && (drilling() || usePilot->isChecked());
        standardBox->setEnabled(!drilling());
        form->setRowVisible(through,drilling());
        form->setRowVisible(hole,drilling());
        form->setRowVisible(tip,drilling() && !through->isChecked());
        form->setRowVisible(reverseBox,!drilling());
        hole->setEnabled(!through->isChecked());
        if (drilling() && through->isChecked()) hole->setValue(faceInfo.length);
        form->setRowVisible(legacy, definition.thread.legacySweep && !active && faceValid && !faceInfo.conical && standardBox->currentIndex() <= 3);
        form->setRowVisible(usePilot, available && !drilling());
        for (QWidget *widget : std::array<QWidget*,4>{gradeBox, manual, pilotBox, pilotNote})
            form->setRowVisible(widget, active);
        if (!active) return;
        const QSignalBlocker block(gradeBox);
        gradeBox->clear();
        for (int grade = 4; grade <= 8; ++grade)
            if (ForgeCad::threadPilot(nominal(), pitchBox->value(), grade).diameter > 0)
                gradeBox->addItem(QString::number(grade) + QStringLiteral("H"), grade);
        const int chosen = gradeBox->findData(requestedGrade);
        gradeBox->setCurrentIndex(chosen >= 0 ? chosen : std::min(2, gradeBox->count()-1));
        gradeBox->setEnabled(gradeBox->count() > 0);
        const auto limit = ForgeCad::threadPilot(nominal(), pitchBox->value(), gradeBox->currentData().toInt());
        const auto fmt = [&](double mm) { return ForgeCad::formatLength(mm, 6, true, &dialog); };
        pilotBox->setEnabled(manual->isChecked());
        if (!manual->isChecked()) pilotBox->setValue(limit.diameter > 0 ? limit.diameter : faceInfo.diameter);
        if (!(limit.diameter > 0)) {
            pilotNote->setText(QStringLiteral("Passo non tabulato. Usa il diametro manuale senza classe ISO."));
            return;
        }
        QString note = QStringLiteral("D1 da %1 a %2. Centro campo %3.").arg(fmt(limit.minimum), fmt(limit.maximum), fmt(limit.diameter));
        if (manual->isChecked() && (pilotBox->value() < limit.minimum - 1e-10 || pilotBox->value() > limit.maximum + 1e-10))
            note += QStringLiteral(" Attenzione, valore fuori classe.");
        if (!drilling() && std::abs(pilotBox->value()-faceInfo.diameter) > ForgeCad::Kernel::linearResolution())
            note += QStringLiteral(" Il foro cambia su tutta la lunghezza della faccia.");
        pilotNote->setText(note);
    };
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.firstBody = candidates.at(bodyBox->currentIndex());
        if (whole()) d.thread.centers = {sketchSource};
        d.thread.standard = standardBox->currentIndex();
        d.thread.designation = sizeBox->currentText();
        d.thread.pitch = pitchBox->value();
        const bool pilot = supportsPilot() && (drilling() || usePilot->isChecked());
        d.thread.holeDepth = drilling() ? hole->value() : 0;
        d.thread.tipAngle = tip->value();
        d.thread.throughHole = drilling() && through->isChecked();
        d.thread.nominalDiameter = pilot ? nominal() : 0;
        d.thread.pilotClass = pilot && gradeBox->count() ? gradeBox->currentData().toInt() : 6;
        d.thread.manualPilot = pilot && manual->isChecked() ? pilotBox->value() : 0;
        d.thread.legacySweep = legacy->isChecked() && !pilot;
        d.thread.length = lengthBox->value();
        d.thread.leftHanded = handBox->currentIndex() == 1;
        d.thread.reverse = !drilling() && reverseBox->isChecked();
        return d;
    };
    const auto showCenters = [&] {
        QVector<GeometryRef> marks;
        if (!centers.isEmpty()) {
            for (int i = 0; i < centers.size(); ++i) {
                const auto &source = centers.at(i).source;
                GeometryRef mark{5, candidates.at(bodyBox->currentIndex()), {}, source.point};
                const int flags = (source.kind >= 0 ? 1 : 0) | (centerList->currentRow() == i ? 2 : 0);
                mark.element = {ForgeCad::kThreadCenterRole,i,flags};
                marks.append(mark);
            }
        } else if (faceValid) marks.append({5, candidates.at(bodyBox->currentIndex()), {}, definition.thread.face});
        viewport->setReferenceMarks(marks);
    };
    QObject::connect(centerList,&QListWidget::currentRowChanged,&dialog,showCenters);
    const auto refresh = [&] {
        updatePilot();
        const double diameter = supportsPilot() && (drilling() || usePilot->isChecked()) ? pilotBox->value() : faceInfo.diameter;
        diagram->setValues(faceInfo.internal,pitchBox->value(),lengthBox->value(),
                           drilling() ? hole->value() : faceInfo.length,
                           drilling() ? tip->value() : 0.,diameter,drilling() && through->isChecked());
        diagram->setVisible(faceValid);
        const bool hasCenters = !centers.isEmpty();
        form->setRowVisible(centerList,hasCenters);
        form->setRowVisible(actions,hasCenters && !whole());
        form->setRowVisible(faceButton,!whole());
        faceButton->setChecked(picking);
        faceButton->setText(!hasCenters ? QStringLiteral("Scegli punto o cilindro…")
            : picking ? QStringLiteral("Fine selezione") : QStringLiteral("Aggiungi centri…"));
        showCenters();
        if (!sketchError.isEmpty()) {
            setStatus(sketchError,true);
            scope->label->setText(QStringLiteral("controlla schizzo e corpo"));
            viewport->clearPreview();
            return;
        }
        if (picking && !hasCenters) {
            setStatus(QStringLiteral("Scegli uno schizzo dall’albero o clicca i centri su un piano. Il mirino verde indica un aggancio. Puoi anche scegliere un cilindro."),false);
            scope->label->setText(QStringLiteral("scegli il centro o il cilindro"));
            viewport->clearPreview();
            return;
        }
        if (!faceValid) { setStatus(QStringLiteral("Seleziona un punto su un piano o un cilindro."), true); scope->label->setText(QStringLiteral("seleziona una posizione")); viewport->clearPreview(); return; }
        setStatus(whole() ? (hasCenters ? QStringLiteral("Tutti i punti sono associativi. Modifica lo schizzo per aggiungere o eliminare fori.")
                                       : QStringLiteral("Schizzo senza punti. Il gruppo rimane attivo e attende nuovi punti."))
            : !picking ? QString() : replacing >= 0
            ? QStringLiteral("Scegli la nuova posizione del centro %1.").arg(replacing+1)
            : QStringLiteral("Clicca altri centri sulla stessa faccia. Esc termina la selezione. Conferma crea i fori."),false);
        scope->request(current());
    };
    const auto beginPick = [&](int slot = -1) {
        replacing = slot;
        const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace | ForgeCad::kThreadCenterRole, replaced);
        picking = error.isEmpty();
        refresh();
        if (!picking) setStatus(error, true);
    };
    const auto setFirst = [&] {
        if (centers.isEmpty()) { definition.thread.face = {}; return; }
        const auto &first = centers.constFirst().source.point;
        definition.thread.face.x = first.x;
        definition.thread.face.y = first.y;
        definition.thread.face.z = first.z;
    };
    // La lista mostra il risultato dell'espansione. La definizione consegnata
    // al modello da current() conserva soltanto lo schizzo.
    const auto loadSketch = [&](bool autoBody) {
        picking = false;
        replacing = -1;
        viewport->cancelReferencePick();
        const bool keepSettings = faceValid && faceInfo.planar && !initializing;
        const int index = pointSketch->currentData().toInt();
        centers.clear();
        sketchError.clear();
        faceValid = false;
        if (index < 0) {
            sketchError = QStringLiteral("Scegli un altro schizzo per ripristinare il gruppo.");
        } else {
            const auto &sketch = viewport->sketches().at(index);
            sketchSource.source = {7,index,{},{},sketch.storyId};
            centers.append(sketchSource);
            sketchError = ForgeCad::resolveThreadCenters(definition.thread,owner,viewport->sketches(),viewport->extrusions());
            if (sketchError.isEmpty() && !centers.isEmpty()) {
                const auto match = [&](int row) {
                    const auto &body = viewport->extrusions().at(candidates.at(row));
                    return body.solid && body.forgeBody && ForgeCad::threadSketchFace(*body.forgeBody,sketch,centers,definition.thread.face);
                };
                int row = bodyBox->currentIndex();
                // Se due corpi hanno facce sovrapposte, privilegia il corpo
                // logico che porta lo schizzo, anche dopo altre lavorazioni.
                if (autoBody && replaced < 0 && sketch.support && sketch.support->kind == 5) {
                    const auto &bodies = viewport->extrusions();
                    const int support = ForgeCad::sketchReferenceSourceIndex(*sketch.support,viewport->sketches(),bodies);
                    if (support >= 0) {
                        const auto id = bodies.at(support).modelBodyId;
                        for (int i = 0; i < candidates.size(); ++i)
                            if (candidates.at(i) == support || (id && bodies.at(candidates.at(i)).modelBodyId == id)) {
                                row = i;
                                break;
                            }
                    }
                }
                if (!match(row)) {
                    row = -1;
                    if (autoBody && replaced < 0) {
                        for (int i = 0; i < candidates.size(); ++i) {
                            if (!match(i)) continue;
                            if (row >= 0) { row = -1; break; }
                            row = i;
                        }
                    }
                }
                if (row < 0) sketchError = QStringLiteral("Scegli un corpo con una faccia sul piano dello schizzo che contenga i punti.");
                else {
                    const QSignalBlocker block(bodyBox);
                    bodyBox->setCurrentIndex(row);
                    definition.firstBody = candidates.at(row);
                }
            } else if (sketchError.isEmpty() && savedSketch && index == preferred) {
                definition.thread.face = initial.thread.face;
            } else if (sketchError.isEmpty()) sketchError = QStringLiteral("Lo schizzo non contiene punti.");
        }
        if (sketchError.isEmpty()) {
            sketchError = readFace(!keepSettings);
            if (!faceValid || !faceInfo.planar) sketchError = QStringLiteral("Verifica il piano di foratura e il corpo selezionato.");
        }
        if (!sketchError.isEmpty()) {
            faceValid = false;
            faceInfoLabel->clear();
        } else if (!keepSettings) populateSizes();
        listCenters(0);
        refresh();
    };
    QObject::connect(pointSketch,&QComboBox::currentIndexChanged,&dialog,[&] {
        if (whole()) { loadSketch(true); return; }
        sketchError.clear();
        // Passando ai singoli, restano selezionati i punti attuali con i loro legami.
        if (centers.isEmpty() || !faceValid) {
            centers.clear();
            definition.thread.face = {};
            listCenters(0);
            beginPick();
        } else refresh();
    });
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            picking = false;
            const int slot = replacing;
            replacing = -1;
            if (picked && ref.kind == 7 && ref.element.kind == -1) {
                const int item = pointSketch->findData(ref.index);
                if (item > 0) pointSketch->setCurrentIndex(item);
                else { beginPick(); setStatus(QStringLiteral("Scegli uno schizzo precedente con punti."),true); }
                return;
            }
            if (!picked || ref.kind != 5) { refresh(); return; }
            const int body = resultBodyForPick(viewport,candidates,ref.index);
            const bool planar = ref.element.kind == ForgeCad::kThreadCenterRole;
            if (body < 0 || (!centers.isEmpty() && (!planar || body != definition.firstBody
                || ref.point.subshape != faceInfo.face))) {
                beginPick(slot);
                setStatus(QStringLiteral("Scegli un centro sulla stessa faccia del primo foro."),true);
                return;
            }
            const bool first = centers.isEmpty();
            if (planar) {
                ThreadCenter center = viewport->pickedThreadCenter();
                for (int i = 0; i < centers.size(); ++i) {
                    const auto &p = centers.at(i).source.point;
                    if (i != slot && std::hypot(p.x-ref.point.x,p.y-ref.point.y,p.z-ref.point.z) <= ForgeCad::sketchConnectionTolerance()) {
                        centerList->setCurrentRow(i);
                        beginPick(slot);
                        setStatus(QStringLiteral("Centro %1 già selezionato.").arg(i+1),true);
                        return;
                    }
                }
                if (slot >= 0) centers[slot] = center;
                else centers.append(center);
            }
            if (first) {
                const QSignalBlocker block(bodyBox);
                bodyBox->setCurrentIndex(candidates.indexOf(body));
                definition.firstBody = body;
                definition.thread.face = ref.point;
            }
            if (planar) setFirst();
            const QString error = readFace(first);
            if (first) populateSizes();
            listCenters(slot >= 0 ? slot : int(centers.size())-1);
            if (planar && slot < 0 && faceValid) beginPick();
            else refresh();
            if (!error.isEmpty()) setStatus(error,true);
        });
    };
    QObject::connect(faceButton, &QPushButton::clicked, &dialog, [&] {
        if (picking) { replacing = -1; picking = false; viewport->cancelReferencePick(); refresh(); }
        else beginPick();
    });
    QObject::connect(replace,&QPushButton::clicked,&dialog,[&] {
        if (centerList->currentRow() >= 0) beginPick(centerList->currentRow());
    });
    QObject::connect(remove,&QPushButton::clicked,&dialog,[&] {
        const int row = centerList->currentRow();
        if (row < 0) return;
        centers.removeAt(row);
        replacing = -1;
        setFirst();
        readFace(false);
        listCenters(row);
        if (centers.isEmpty()) beginPick();
        else refresh();
    });
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (whole()) { loadSketch(false); return; }
        centers.clear(); replacing = -1; listCenters(0);
        definition.thread.face = {}; readFace(); populateSizes(); refresh();
    });
    QObject::connect(standardBox, &QComboBox::currentIndexChanged, &dialog, [&] { definition.thread.designation.clear(); populateSizes(); refresh(); });
    QObject::connect(sizeBox, &QComboBox::currentIndexChanged, &dialog, [&] { if (sizeBox->currentIndex() >= 0) pitchBox->setValue(sizeBox->currentData().toDouble()); refresh(); });
    QObject::connect(legacy, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(usePilot, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(manual, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(gradeBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        requestedGrade = gradeBox->currentData().toInt();
        refresh();
    });
    double blindDepth = 0;
    QObject::connect(through, &QCheckBox::toggled, &dialog, [&](bool on) {
        if (on) blindDepth = hole->value();
        else hole->setValue(blindDepth > 0 ? blindDepth : faceInfo.length*.65);
        refresh();
    });
    for (auto *field : {pitchBox, lengthBox, pilotBox, hole, tip}) {
        field->onReturn = refresh;
        QObject::connect(field, &QDoubleSpinBox::editingFinished, &dialog, refresh);
    }
    QObject::connect(handBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(reverseBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        if (!sketchError.isEmpty()) return sketchError;
        if (!faceValid) return QStringLiteral("Seleziona il centro o il cilindro.");
        return apply(current());
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        installPicker();
        if (whole()) {
            loadSketch(true);
            initializing = false;
            return;
        }
        const auto error = ForgeCad::resolveThreadCenters(definition.thread,
            replaced < 0 ? int(viewport->extrusions().size()) : replaced, viewport->sketches(),viewport->extrusions());
        readFace();
        listCenters(0);
        populateSizes();
        initializing = false;
        if (!faceValid && replaced < 0) beginPick();
        else refresh();
        if (!error.isEmpty()) setStatus(error,true);
    });
    viewport->cancelReferencePick(); viewport->setReferencePickCallback(nullptr); viewport->setReferenceMarks({});
    return accepted;
}

bool booleanDialog(QMainWindow *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                          const std::function<QString(const ExtrusionObject &)> &apply) {
    QVector<int> indices = viewport->resultBodiesBefore(replaced);
    // In modifica gli operandi attuali restano scelti anche se non sono piu' l'ultimo stadio del loro corpo.
    for (int operand : QVector<int>{initial.firstBody, initial.secondBody} + initial.booleanTools)
        if (operand >= 0 && operand < viewport->extrusions().size() && (replaced < 0 || operand < replaced) && !indices.contains(operand))
            indices.append(operand);
    std::sort(indices.begin(), indices.end());
    if (indices.size() < 2) {
        QMessageBox::information(parent, title, QStringLiteral("Servono almeno due corpi nella scena (solidi, o un solido e una superficie)."));
        return false;
    }
    const auto label = [&](int index) {
        const bool used = index == initial.firstBody || index == initial.secondBody || initial.booleanTools.contains(index);
        return resultBodyLabel(viewport, index, !used);
    };
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("boolean"));
    dialog.setObjectName(QStringLiteral("booleanDialog"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *operationBox = new QComboBox(&dialog);
    operationBox->addItems({QStringLiteral("Unione"), QStringLiteral("Intersezione"), QStringLiteral("Differenza (A meno gli strumenti)")});
    operationBox->setCurrentIndex(qBound(0, initial.operation, 2));
    auto *firstBox = new QComboBox(&dialog);
    firstBox->setObjectName(QStringLiteral("booleanFirst"));
    for (int index : indices) firstBox->addItem(label(index));
    int first = int(indices.indexOf(initial.firstBody));
    if (first < 0) first = 0;
    firstBox->setCurrentIndex(first);
    auto *toolList = new QListWidget(&dialog);
    toolList->setObjectName(QStringLiteral("booleanTools"));
    toolList->setMinimumHeight(110);
    QVector<int> chosen;
    if (initial.secondBody >= 0) chosen = QVector<int>{initial.secondBody} + initial.booleanTools;
    for (int index : indices) {
        auto *item = new QListWidgetItem(label(index), toolList);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(chosen.contains(index) ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, index);
    }
    // Di partenza, con un solo candidato oltre ad A, e' quello.
    if (chosen.isEmpty() && indices.size() == 2) toolList->item(first == 0 ? 1 : 0)->setCheckState(Qt::Checked);
    auto *pickFirst = new QPushButton(QStringLiteral("A dalla vista"), &dialog);
    auto *pickTools = new QPushButton(QStringLiteral("Strumenti dalla vista"), &dialog);
    pickFirst->setObjectName(QStringLiteral("booleanPickFirst"));
    pickTools->setObjectName(QStringLiteral("booleanPickTools"));
    for (QPushButton *button : {pickFirst, pickTools}) {
        configurePickStep(button);
        button->setToolTip(QStringLiteral("Clicca i corpi nella vista (di nuovo uno strumento per toglierlo); Esc nella vista termina"));
    }
    pickTools->setToolTip(QStringLiteral("Clicca per aggiungere/togliere un corpo, oppure trascina un rettangolo per aggiungerne piu' insieme; Esc termina"));
    auto *pickRow = new QWidget(&dialog);
    auto *pickLayout = new QHBoxLayout(pickRow);
    pickLayout->setContentsMargins(0, 0, 0, 0);
    pickLayout->addWidget(pickFirst);
    pickLayout->addWidget(pickTools);
    auto *status = new FunctionMessage(&dialog);
    form->addRow(QStringLiteral("Operazione:"), operationBox);
    form->addRow(QStringLiteral("Oggetto A:"), firstBox);
    form->addRow(QStringLiteral("Strumenti:"), toolList);
    form->addRow(QString(), pickRow);
    form->addRow(wrappedNote(QStringLiteral("Spunta gli strumenti oppure usa Strumenti dalla vista: clic per aggiungere/togliere, rettangolo per aggiungerne piu' insieme. Da sinistra a destra: corpi interamente inclusi; da destra a sinistra: anche attraversati. Esc termina la selezione."), &dialog));
    form->addRow(status);
    const PreviewScope scope(viewport, dialog, form, replaced);
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    const auto current = [&] {
        ExtrusionObject body = initial;
        body.operation = operationBox->currentIndex();
        body.firstBody = indices.at(firstBox->currentIndex());
        QVector<int> tools;
        for (int row = 0; row < toolList->count(); ++row) {
            QListWidgetItem *item = toolList->item(row);
            const int index = item->data(Qt::UserRole).toInt();
            if (item->checkState() == Qt::Checked && index != body.firstBody) tools.append(index);
        }
        body.secondBody = tools.value(0, -1);
        body.booleanTools = tools.mid(1);
        return body;
    };
    // 0: nessuna scelta nella vista, 1: A, 2: strumenti. Durante la scelta
    // l'anteprima si toglie: nella vista restano i corpi da cliccare.
    int picking = 0;
    std::function<void(const QVector<int> &)> pickGroup;
    const auto refresh = [&] {
        // A non e' uno strumento.
        const int a = indices.at(firstBox->currentIndex());
        {
            const QSignalBlocker blocker(toolList);  // setFlags darebbe itemChanged
            for (int row = 0; row < toolList->count(); ++row) {
                QListWidgetItem *item = toolList->item(row);
                const bool self = item->data(Qt::UserRole).toInt() == a;
                item->setFlags(self ? item->flags() & ~Qt::ItemIsEnabled : item->flags() | Qt::ItemIsEnabled);
            }
        }
        pickFirst->setChecked(picking == 1);
        pickTools->setChecked(picking == 2);
        pickTools->setText(picking == 2 ? QStringLiteral("Termina selezione") : QStringLiteral("Strumenti dalla vista"));
        const ExtrusionObject body = current();
        QVector<GeometryRef> marks;
        for (int index : QVector<int>{body.firstBody, body.secondBody} + body.booleanTools) {
            if (index < 0) continue;
            GeometryRef ref; ref.kind = 9; ref.index = index;  // Contorno del corpo, solo per la visualizzazione.
            marks.append(ref);
        }
        viewport->setReferenceMarks(marks);
        viewport->setBodyBoxPickCallback(picking == 2 ? pickGroup : std::function<void(const QVector<int> &)>());
        viewport->setPickBodies(picking ? indices : QVector<int>());
        if (picking) {
            scope.label->setText(QStringLiteral("scelta dei corpi nella vista"));
            viewport->clearPreview();
            return;
        }
        if (body.secondBody < 0) {
            scope.label->setText(QStringLiteral("scegli almeno uno strumento"));
            viewport->clearPreview();
            return;
        }
        scope.request(body);
    };
    pickGroup = [&](const QVector<int> &bodies) {
        if (picking != 2) return;
        int added = 0;
        {
            const QSignalBlocker blocker(toolList);
            for (int row = 0; row < toolList->count(); ++row) {
                auto *item = toolList->item(row);
                const int index = item->data(Qt::UserRole).toInt();
                if (!bodies.contains(index) || index == indices.at(firstBox->currentIndex())
                    || !(item->flags() & Qt::ItemIsEnabled) || item->checkState() == Qt::Checked) continue;
                item->setCheckState(Qt::Checked);
                ++added;
            }
        }
        setStatus(added ? QStringLiteral("%1 corpi aggiunti agli strumenti. Puoi continuare a selezionare; Esc termina.").arg(added)
                        : QStringLiteral("Nessun nuovo strumento nel riquadro."), false);
        refresh();
    };
    const auto startPick = [&](int mode) {
        if (picking == mode) {
            picking = 0;
            viewport->cancelReferencePick();
            setStatus(QString(), false);
            refresh();
            return;
        }
        picking = mode;
        refresh();  // via l'anteprima prima di scegliere
        const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);
        if (!error.isEmpty()) {
            picking = 0;
            setStatus(error, true);
        } else {
            setStatus(mode == 1 ? QStringLiteral("Clicca il corpo A nella vista.")
                                : QStringLiteral("Clicca gli strumenti o trascina un rettangolo per aggiungerne piu' insieme; Esc termina."), false);
        }
        refresh();
    };
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        if (!picked || !picking) {
            picking = 0;
            setStatus(QString(), false);
            refresh();
            return;
        }
        const int body = resultBodyForPick(viewport, indices, ref.index);
        if (body < 0) {
            setStatus(QStringLiteral("Quel corpo non e' tra quelli disponibili in questo punto della storia."), true);
        } else if (picking == 1) {
            const QSignalBlocker blocker(firstBox);
            firstBox->setCurrentIndex(int(indices.indexOf(body)));
            picking = 2;  // poi gli strumenti
            setStatus(QStringLiteral("A: %1. Ora scegli gli strumenti con clic o rettangolo; Esc termina.").arg(resultBodyLabel(viewport, body, false)), false);
        } else if (body == indices.at(firstBox->currentIndex())) {
            setStatus(QStringLiteral("Quel corpo e' A: non puo' essere anche uno strumento."), true);
        } else {
            for (int row = 0; row < toolList->count(); ++row) {
                QListWidgetItem *item = toolList->item(row);
                if (item->data(Qt::UserRole).toInt() != body) continue;
                const QSignalBlocker blocker(toolList);
                item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
            }
            setStatus(QString(), false);
        }
        if (picking) {
            const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);  // si continua a scegliere
            if (!error.isEmpty()) picking = 0;
        }
        refresh();
    });
    QObject::connect(pickFirst, &QPushButton::clicked, &dialog, [&] { startPick(1); });
    // A e' gia' indicato dal menu (il primo corpo se non c'e' una preselezione).
    // Aprire gli strumenti anche in quel caso: il primo trascinamento deve
    // selezionare, non restare nel picker singolo di A che ruota la scena.
    if (replaced < 0) startPick(2);
    QObject::connect(pickTools, &QPushButton::clicked, &dialog, [&] { startPick(2); });
    QObject::connect(operationBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(firstBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(toolList, &QListWidget::itemChanged, &dialog, refresh);
    refresh();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const bool accepted = runFunctionPanel(parent, viewport, dialog, form, buttons, [&] {
        if (picking) {
            picking = 0;
            viewport->cancelReferencePick();
            viewport->setPickBodies({});
            refresh();
        }
        const ExtrusionObject body = current();
        if (body.secondBody < 0) return QStringLiteral("Scegli almeno uno strumento.");
        return apply(body);
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setBodyBoxPickCallback({});
    viewport->setReferenceMarks({});
    viewport->setPickBodies({});
    return accepted;
}

bool draftDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced,
                        const ExtrusionObject &initial, const std::function<QString(const ExtrusionObject &)> &apply) {
    QVector<int> candidates = viewport->resultBodiesBefore(replaced);
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](int i) { return !viewport->extrusions().at(i).forgeBody; }), candidates.end());
    if (initial.firstBody >= 0 && initial.firstBody < viewport->extrusions().size()
        && (replaced < 0 || initial.firstBody < replaced) && !candidates.contains(initial.firstBody)) candidates.append(initial.firstBody);
    if (candidates.isEmpty()) { QMessageBox::information(window, title, QStringLiteral("Crea prima un solido o una superficie da sformare.")); return false; }
    ExtrusionObject definition = initial;
    definition.feature = BodyFeature::Draft;
    definition.operation = -1;
    if (!candidates.contains(definition.firstBody)) definition.firstBody = candidates.last();
    if (definition.draftNeutral.kind < 0) { definition.draftNeutral.kind = 1; definition.draftNeutral.index = 0; }
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("draft"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *bodyBox = new QComboBox(&dialog);
    for (int i : candidates) bodyBox->addItem(logicalBodyLabel(viewport, i));
    bodyBox->setCurrentIndex(candidates.indexOf(definition.firstBody));
    bodyBox->setEnabled(replaced < 0);
    auto *faces = new QPushButton(QStringLiteral("Scegli facce"), &dialog); configurePickStep(faces);
    auto *allSides = new QPushButton(QStringLiteral("Tutti i fianchi"), &dialog);
    allSides->setObjectName(QStringLiteral("draftAllSides"));
    allSides->setToolTip(QStringLiteral("Seleziona le facce laterali del profilo, comprese quelle dei fori. Esclude le basi riconosciute anche con un piano neutro inclinato."));
    auto *clear = new QPushButton(QStringLiteral("Azzera facce"), &dialog);
    auto *faceCount = new QLabel(&dialog);
    auto *neutralBox = new QComboBox(&dialog);
    neutralBox->addItems({QStringLiteral("XY"), QStringLiteral("XZ"), QStringLiteral("YZ"), QStringLiteral("Riferimento nella vista")});
    neutralBox->setCurrentIndex(definition.draftNeutral.kind == 1 ? qBound(0, definition.draftNeutral.index, 2) : 3);
    auto *neutralPick = new QPushButton(QStringLiteral("Scegli piano / faccia neutra"), &dialog); configurePickStep(neutralPick);
    auto *neutralLabel = new QLabel(&dialog); neutralLabel->setWordWrap(true);
    auto *angle = new ForgeCad::ExpressionSpinBox(&dialog);
    angle->setDecimals(4); angle->setRange(-88.9999, 88.9999); angle->setSuffix(QStringLiteral("°"));
    angle->setValue(definition.draftAngle); angle->setKeyboardTracking(false);
    auto *reverse = new QCheckBox(QStringLiteral("Inverti direzione di estrazione"), &dialog); reverse->setChecked(definition.draftReverse);
    auto *status = new FunctionMessage(&dialog); form->addRow(QStringLiteral("Corpo:"), bodyBox);
    form->addRow(QStringLiteral("Facce:"), faces); form->addRow(faceCount); form->addRow(allSides, clear);
    form->addRow(QStringLiteral("Piano neutro:"), neutralBox); form->addRow(neutralPick); form->addRow(neutralLabel);
    form->addRow(QStringLiteral("Angolo:"), angle); form->addRow(reverse);
    auto *rounds = new QComboBox(&dialog);
    rounds->setObjectName(QStringLiteral("draftRoundMode"));
    rounds->addItems({QStringLiteral("Conico"), QStringLiteral("Raggio costante")});
    rounds->setCurrentIndex(definition.draftConstantRadius ? 1 : 0);
    rounds->setToolTip(QStringLiteral("Raggio costante rimuove e ricostruisce i raccordi cilindrici fra due piani tangenti."));
    form->addRow(QStringLiteral("Raccordi:"), rounds);
    form->addRow(wrappedNote(QStringLiteral("Il piano neutro resta fisso. Un angolo positivo restringe il solido nel verso di estrazione, uno negativo lo allarga. "
        "Per i profili estrusi con archi, spline e NURBS puoi inclinare il piano neutro se i fianchi conservano le giunzioni. La selezione si estende ai fianchi tangenti fino allo spigolo netto. "
        "Su una rivoluzione il piano inclinato può tagliare più volte ogni meridiano. Le tracce possono uscire dalle basi se il meridiano si prolunga senza tangenze. "
        "Su una lamina con più sezioni neutre il segno dell’angolo deve far incontrare i fianchi. "
        "Un piano neutro esterno può separare un prisma concavo in più solidi. Con Tutti i fianchi si inclinano anche le pareti dei fori."), &dialog));
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); form->addRow(buttons);
    PreviewScope scope(viewport, dialog, form, replaced);
    int picking = 0;  // 1 facce, 2 piano neutro
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.draftAngle = angle->value(); d.draftReverse = reverse->isChecked();
        d.draftConstantRadius = rounds->currentIndex() == 1;
        return d;
    };
    const auto refresh = [&] {
        faceCount->setText(QStringLiteral("%1 facce scelte").arg(definition.offsetFaces.size()));
        neutralLabel->setText(ForgeCad::geometryRefText(definition.draftNeutral, viewport->sketches(), viewport->extrusions()));
        faces->setChecked(picking == 1); neutralPick->setChecked(picking == 2);
        QVector<GeometryRef> marks;
        for (const EdgePoint &point : definition.offsetFaces) { GeometryRef r; r.kind = 5; r.index = definition.firstBody; r.point = point; marks.append(r); }
        if (definition.draftNeutral.kind >= 0) marks.append(definition.draftNeutral);
        viewport->setReferenceMarks(marks);
        if (picking || definition.offsetFaces.isEmpty() || definition.draftNeutral.kind < 0) {
            scope.label->setText(picking ? QStringLiteral("termina la scelta per vedere l'anteprima")
                                        : QStringLiteral("scegli le facce e il piano neutro"));
            viewport->clearPreview();
            return;
        }
        scope.request(current());
    };
    const auto beginPick = [&](int mode) {
        viewport->cancelReferencePick();
        picking = mode;
        const QString error = viewport->beginReferencePick(mode == 1 ? ForgeCad::DatumRoleFace : ForgeCad::DatumRolePlane, replaced);
        if (!error.isEmpty()) { picking = 0; status->setText(error); }
        else status->setText(mode == 1 ? QStringLiteral("Clicca le facce; un secondo clic le toglie. Esc termina la scelta.") : QStringLiteral("Clicca una faccia piana o un piano di costruzione."));
        refresh();
    };
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        const int mode = picking;
        picking = 0;
        if (!picked) { status->clear(); refresh(); return; }
        if (mode == 2) {
            ForgeCad::ResolvedRef resolved;
            QString error;
            if (ForgeCad::resolveGeometryRef(ref, replaced < 0 ? viewport->extrusions().size() : replaced, viewport->sketches(), viewport->extrusions(), resolved, &error) && resolved.hasPlane) {
                definition.draftNeutral = ref;
                const QSignalBlocker blocker(neutralBox); neutralBox->setCurrentIndex(ref.kind == 1 ? ref.index : 3);
                status->clear();
            } else status->setText(error.isEmpty() ? QStringLiteral("Il riferimento deve essere piano.") : error);
        } else if (mode == 1) {
            const int body = ref.kind == 5 ? resultBodyForPick(viewport, candidates, ref.index) : -1;
            if (body != definition.firstBody) status->setText(QStringLiteral("Scegli una faccia del corpo indicato nel pannello."));
            else {
                const auto &shape = *viewport->extrusions().at(body).forgeBody;
                const auto face = ForgeCad::resolveFaceReference(shape, ref.point, 1e-6);
                int existing = -1;
                for (int i = 0; i < definition.offsetFaces.size(); ++i)
                    if (ForgeCad::resolveFaceReference(shape, definition.offsetFaces.at(i), 1e-6) == face) existing = i;
                if (face.valid()) {
                    if (existing >= 0) definition.offsetFaces.remove(existing); else definition.offsetFaces.append(ref.point);
                }
            }
            // Selezione continua: l'anteprima parte alla fine della scelta.
            picking = 1;
            const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);
            if (!error.isEmpty()) { picking = 0; status->setText(error); }
        }
        refresh();
    });
    QObject::connect(faces, &QPushButton::clicked, &dialog, [&] {
        if (picking == 1) { viewport->cancelReferencePick(); picking = 0; status->clear(); refresh(); } else beginPick(1);
    });
    QObject::connect(neutralPick, &QPushButton::clicked, &dialog, [&] {
        if (picking == 2) { viewport->cancelReferencePick(); picking = 0; refresh(); } else beginPick(2);
    });
    QObject::connect(allSides, &QPushButton::clicked, &dialog, [&] {
        using namespace ForgeCad::Kernel;
        viewport->cancelReferencePick();
        picking = 0;
        ForgeCad::ResolvedRef neutral;
        QString error;
        const auto &bodies = viewport->extrusions();
        const int owner = replaced<0 ? int(bodies.size()) : replaced;
        if (!ForgeCad::resolveGeometryRef(definition.draftNeutral,owner,viewport->sketches(),bodies,neutral,&error)
                || !neutral.hasPlane) {
            status->setText(QStringLiteral("Scegli prima un piano neutro valido."));
            refresh();
            return;
        }
        const auto shape = bodies.value(definition.firstBody).forgeBody;
        if (!shape) return;
        QVector<EdgePoint> selection;
        for (auto id : draftSideFaces(*shape,neutral.direction)) {
            Vec3 point;
            if (!faceInteriorPoint(*shape,id,point)) {
                status->setText(QStringLiteral("Selezione automatica incompleta. Scegli le facce nella vista."));
                refresh();
                return;
            }
            selection.append(ForgeCad::faceReference(*shape,id,point));
        }
        definition.offsetFaces = selection;
        if (selection.isEmpty()) status->setText(QStringLiteral("Nessun fianco rispetto al piano scelto."));
        else status->clear();
        refresh();
    });
    QObject::connect(clear, &QPushButton::clicked, &dialog, [&] { definition.offsetFaces.clear(); refresh(); });
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        viewport->cancelReferencePick(); picking = 0; definition.firstBody = candidates.at(bodyBox->currentIndex()); definition.offsetFaces.clear(); refresh();
    });
    QObject::connect(neutralBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (neutralBox->currentIndex() == 3) { beginPick(2); return; }
        viewport->cancelReferencePick(); picking = 0;
        definition.draftNeutral = {}; definition.draftNeutral.kind = 1; definition.draftNeutral.index = neutralBox->currentIndex(); refresh();
    });
    QObject::connect(angle, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(reverse, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(rounds, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        viewport->cancelReferencePick();
        picking = 0;
        if (definition.offsetFaces.isEmpty()) {
            refresh();
            return QStringLiteral("Scegli almeno una faccia.");
        }
        return apply(current());
    };
    QTimer::singleShot(0, &dialog, [&] { if (definition.offsetFaces.isEmpty()) beginPick(1); else refresh(); });
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit);
    viewport->cancelReferencePick(); viewport->setReferencePickCallback(nullptr); viewport->setReferenceMarks({});
    return accepted;
}

bool revolutionDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                             bool fixedSketch, const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<SketchObject> &sketches = viewport->sketches();
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("revolution"), {QStringLiteral("Rivoluzione"), QStringLiteral("Modifica rivoluzione")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    form->addRow(new FeatureOperationDiagram(FeatureOperationDiagram::Revolution, &dialog));
    auto *sketchBox = new QComboBox(&dialog);
    for (const SketchObject &item : sketches) sketchBox->addItem(item.name);
    sketchBox->setCurrentIndex(qBound(0, initial.sketchIndex, int(sketches.size()) - 1));
    sketchBox->setEnabled(!fixedSketch);
    GeometryRef axisRef = initial.revolveAxis == kRevolveAxisReference ? initial.revolveAxisRef : GeometryRef();
    auto *axisBox = new QComboBox(&dialog);
    const auto fillAxes = [&, axisBox](int sketchIndex) {
        const QSignalBlocker blocker(axisBox);
        axisBox->clear();
        if (sketchIndex < 0 || sketchIndex >= sketches.size()) return;
        const SketchObject &item = sketches.at(sketchIndex);
        int construction = 0, ordinary = 0;
        for (int index = 0; index < item.segments.size(); ++index)
            if (item.isConstructionSegment(index)) axisBox->addItem(QStringLiteral("Linea di costruzione %1").arg(++construction), index);
        for (int index = 0; index < item.segments.size(); ++index)
            if (!item.isConstructionSegment(index)) axisBox->addItem(QStringLiteral("Segmento %1 del profilo").arg(++ordinary), index);
        axisBox->addItem(QStringLiteral("Asse X del piano"), -1);
        axisBox->addItem(QStringLiteral("Asse Y del piano"), -2);
        if (axisRef.kind >= 0)
            axisBox->addItem(QStringLiteral("Nella vista: ") + ForgeCad::geometryRefText(axisRef, sketches, bodies), kRevolveAxisReference);
    };
    fillAxes(sketchBox->currentIndex());
    {
        const int initialAxis = axisBox->findData(initial.revolveAxis);
        if (initialAxis >= 0 && (fixedSketch || initial.revolveAxis == kRevolveAxisReference)) axisBox->setCurrentIndex(initialAxis);
    }
    auto *pickButton = new QPushButton(QStringLiteral("Scegli l'asse nella vista"), &dialog);
    configurePickStep(pickButton);
    pickButton->setToolTip(QStringLiteral("Clicca una retta: un segmento o una linea di costruzione dello schizzo, un asse del modello,\n"
                                          "uno spigolo rettilineo o una faccia cilindrica (il suo asse). Deve stare nel piano dello schizzo."));
    auto *angleBox = new ForgeCad::ExpressionSpinBox(&dialog);
    angleBox->setDecimals(6);
    angleBox->setRange(0.0, 360.0);
    angleBox->setValue(std::abs(initial.revolveAngle));
    angleBox->setSuffix(QStringLiteral(" °"));
    // Inverti il verso: pulsante a due stati (premuto = angolo negativo).
    auto *reverseBox = new QPushButton(ForgeCad::commandIcon(QStringLiteral("reverseDirection")), QStringLiteral("Inverti il verso"), &dialog);
    reverseBox->setCheckable(true);
    reverseBox->setToolTip(QStringLiteral("Ruota nel verso opposto attorno all'asse"));
    reverseBox->setChecked(initial.revolveAngle < 0.0);
    // Come nei raccordi: l'anteprima si calcola con Invio (o con le frecce), non a ogni carattere.
    angleBox->setKeyboardTracking(false);
    ResultOperation operation(dialog, initial, replaced, 1);
    auto *autoBox = new QCheckBox(QStringLiteral("Automatico: i solidi che hanno punti in comune con la rivoluzione"), &dialog);
    autoBox->setChecked(initial.mergeAuto);
    auto *bodyList = new QListWidget(&dialog);
    bodyList->setMinimumHeight(110);
    BodyPicker picker(dialog, viewport, replaced, fillMergeBodyList(bodyList, viewport, replaced, initial.mergeBodies), nullptr, bodyList);
    QWidget *bodyRow = picker.row(bodyList);
    auto *pickStatus = new FunctionMessage(&dialog);
    setFunctionMessageRole(pickStatus, FunctionMessageRole::Hint);
    SketchAreaChoice areas(dialog, viewport, initial.sketchRegions);
    form->addRow(QStringLiteral("Schizzo:"), sketchBox);
    form->addRow(QStringLiteral("Aree:"), areas.row);
    form->addRow(QStringLiteral("Asse:"), axisBox);
    form->addRow(QString(), pickButton);
    form->addRow(QString(), pickStatus);
    form->addRow(QStringLiteral("Angolo:"), angleBox);
    form->addRow(QString(), reverseBox);
    form->addRow(QStringLiteral("Risultato:"), operation.box);
    form->addRow(QString(), operation.automatic);
    form->addRow(QString(), autoBox);
    form->addRow(QStringLiteral("Solidi:"), bodyRow);
    PreviewScope scope(viewport, dialog, form, replaced);
    scope.finished = [&] { operation.showResult(viewport->previewMergeOperation()); };
    const bool initiallyReversed = reverseBox->isChecked();
    const auto current = [&] {
        ExtrusionObject d = initial;
        d.operation = -1;
        d.feature = BodyFeature::Revolution;
        d.sketchIndex = sketchBox->currentIndex();
        d.sketchRegions = areas.references;
        d.plane = sketches.value(d.sketchIndex).plane;
        d.revolveAxis = axisBox->currentIndex() >= 0 ? axisBox->currentData().toInt() : -1;
        d.revolveAxisRef = d.revolveAxis == kRevolveAxisReference ? axisRef : GeometryRef();
        d.revolveAngle = reverseBox->isChecked() ? -angleBox->value() : angleBox->value();
        d.mergeAuto = autoBox->isChecked();
        operation.apply(d);
        d.mergeBodies.clear();
        for (int row = 0; row < bodyList->count(); ++row)
            if (bodyList->item(row)->checkState() == Qt::Checked) d.mergeBodies.append(bodyList->item(row)->data(Qt::UserRole).toInt());
        return d;
    };
    // L'asse scelto, evidenziato nella vista.
    const auto markAxis = [&] {
        const int axis = axisBox->currentIndex() >= 0 ? axisBox->currentData().toInt() : -1;
        GeometryRef mark;
        if (axis >= 0) {
            mark.kind = 7;
            mark.index = sketchBox->currentIndex();
            mark.element = {0, axis, -1};
        } else if (axis == kRevolveAxisReference) {
            mark = axisRef;
        }
        viewport->setReferenceMarks(mark.kind >= 0 ? QVector<GeometryRef>{mark} : QVector<GeometryRef>());
    };
    std::function<void()> refresh;
    refresh = [&] {
        operation.refresh(reverseBox->isChecked() != initiallyReversed);
        const bool merge = !operation.isAutomatic() && operation.box->currentIndex() != 0;
        form->setRowVisible(autoBox, merge);
        form->setRowVisible(bodyRow, merge);
        bodyRow->setEnabled(!autoBox->isChecked());
        if (!merge || autoBox->isChecked()) picker.stop();
        markAxis();
        if (axisBox->currentIndex() < 0) { viewport->clearFeatureHandle(); return; }
        if (!pickButton->isChecked() && !picker.active()) {
            viewport->setFeatureHandle(current(), [&](double value) {
                const QSignalBlocker angleBlocker(angleBox), reverseBlocker(reverseBox);
                angleBox->setValue(std::abs(value));
                reverseBox->setChecked(value < 0);
                refresh();
            });
        } else viewport->clearFeatureHandle();
        scope.request(viewport->withMergeCandidates(current(), replaced >= 0 ? replaced : int(bodies.size())));
    };
    picker.changed = refresh;
    picker.message = [&](const QString &text, bool) { pickStatus->setText(text); };
    picker.starting = [&] {
        viewport->clearFeatureHandle();
        const QSignalBlocker blocker(pickButton);
        pickButton->setChecked(false);
        pickStatus->setText(picker.hint());
    };
    const auto setPicking = [&](bool on) {
        const QSignalBlocker blocker(pickButton);
        pickButton->setChecked(on);
        if (on) { picker.stop(); viewport->clearFeatureHandle(); }
        if (!on) {
            viewport->cancelReferencePick();
            pickStatus->setText(QString());
            refresh();
            return;
        }
        const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleLine, replaced);
        if (!error.isEmpty()) {
            pickButton->setChecked(false);
            pickStatus->setText(error);
            return;
        }
        pickStatus->setText(QStringLiteral("Clicca l'asse nella vista (Esc nella vista: annulla la scelta; lontano dagli oggetti il trascinamento ruota la vista)."));
    };
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        if (picker.handle(picked, ref)) return;
        const QSignalBlocker blocker(pickButton);
        pickButton->setChecked(false);
        pickStatus->setText(QString());
        if (!picked) return;
        // Un segmento dello schizzo stesso: l'asse e' quel segmento (segue lo schizzo).
        if (ref.kind == 7 && ref.index == sketchBox->currentIndex() && ref.element.kind == 0) {
            const int row = axisBox->findData(ref.element.element);
            if (row >= 0) {
                axisBox->setCurrentIndex(row);
                return;
            }
        }
        if (!(ForgeCad::geometryRefRoles(ref, sketches) & ForgeCad::DatumRoleLine)) {
            pickStatus->setText(QStringLiteral("Questo riferimento non e' una retta."));
            return;
        }
        axisRef = ref;
        fillAxes(sketchBox->currentIndex());
        axisBox->setCurrentIndex(axisBox->findData(kRevolveAxisReference));
        refresh();
    });
    QObject::connect(pickButton, &QPushButton::toggled, &dialog, setPicking);
    QObject::connect(sketchBox, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        // Un asse dell'elenco vale per lo schizzo; quello della vista resta.
        areas.clear(index);
        fillAxes(index);
        if (axisRef.kind >= 0) axisBox->setCurrentIndex(axisBox->findData(kRevolveAxisReference));
        refresh();
    });
    QObject::connect(axisBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(angleBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    angleBox->onReturn = refresh;
    QObject::connect(reverseBox, &QPushButton::toggled, &dialog, refresh);
    operation.connect(dialog, refresh);
    QObject::connect(autoBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(bodyList, &QListWidget::itemChanged, &dialog, [&] {
        if (!picker.handling()) refresh();
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    QObject::connect(areas.all, &QPushButton::clicked, &dialog, [&] {
        areas.clear(sketchBox->currentIndex());
        refresh();
    });
    areas.changed = refresh;
    areas.begin(sketchBox->currentIndex());
    refresh();
    const auto run = [&] {
        angleBox->interpretText();  // il valore scritto vale anche senza Invio
        if (axisBox->currentIndex() < 0) return QStringLiteral("Scegli l'asse della rivoluzione.");
        const ExtrusionObject d = current();
        if (d.mergeOperation != 0 && !d.mergeAuto && d.mergeBodies.isEmpty()) return QStringLiteral("Spunta almeno un solido (o scegli Automatico).");
        return apply(d);
    };
    // La finestra non e' modale: la vista si puo' ruotare per vedere il verso e l'asse si sceglie cliccandolo.
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, run);
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback({});
    viewport->setReferenceMarks({});
    viewport->clearFeatureHandle();
    return applied;
}

QString primitiveTitle(PrimitiveKind kind) {
    switch (kind) {
    case PrimitiveKind::Box: return QStringLiteral("Parallelepipedo");
    case PrimitiveKind::Cylinder: return QStringLiteral("Cilindro");
    case PrimitiveKind::Sphere: return QStringLiteral("Sfera");
    case PrimitiveKind::Cone: return QStringLiteral("Cono");
    case PrimitiveKind::Torus: return QStringLiteral("Toro");
    }
    return {};
}

bool primitiveDialog(QWidget *parent, PrimitiveParameters &parameters,
                            const std::function<QString(const PrimitiveParameters &)> &apply ,
                            const PreviewSpec<const PrimitiveParameters &> &preview ) {
    struct SizeField { QString label; double minimum; };
    QVector<SizeField> fields;
    switch (parameters.kind) {
    case PrimitiveKind::Box:
        fields = {{QStringLiteral("Lunghezza (X):"), 1e-6}, {QStringLiteral("Larghezza (Y):"), 1e-6}, {QStringLiteral("Altezza (Z):"), 1e-6}};
        break;
    case PrimitiveKind::Cylinder: fields = {{QStringLiteral("Raggio:"), 1e-6}, {QStringLiteral("Altezza:"), 1e-6}}; break;
    case PrimitiveKind::Sphere: fields = {{QStringLiteral("Raggio:"), 1e-6}}; break;
    case PrimitiveKind::Cone:
        fields = {{QStringLiteral("Raggio alla base:"), 0.0}, {QStringLiteral("Raggio in cima:"), 0.0}, {QStringLiteral("Altezza:"), 1e-6}};
        break;
    case PrimitiveKind::Torus: fields = {{QStringLiteral("Raggio maggiore:"), 1e-6}, {QStringLiteral("Raggio minore:"), 1e-6}}; break;
    }
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("primitive-%1").arg(int(parameters.kind)));
    dialog.setWindowTitle(primitiveTitle(parameters.kind));
    auto *form = dialog.createScrollableForm();
    auto *planeBox = new QComboBox(&dialog);
    planeBox->addItems(planeNames());
    planeBox->setCurrentIndex(qBound(0, parameters.plane, 2));
    form->addRow(QStringLiteral("Piano di base (asse Z = normale):"), planeBox);
    const auto makeSpin = [&dialog](double value, double minimum) {
        auto *spin = new ForgeCad::ExpressionSpinBox(&dialog);
        spin->setDecimals(6);
        spin->setRange(minimum, 100000.0);
        spin->setValue(value);
        return spin;
    };
    QDoubleSpinBox *origin[3];
    const QStringList originLabels = {QStringLiteral("Origine X:"), QStringLiteral("Origine Y:"), QStringLiteral("Origine Z:")};
    for (int axis = 0; axis < 3; ++axis) {
        origin[axis] = makeSpin(parameters.origin[axis], -100000.0);
        form->addRow(originLabels.at(axis), origin[axis]);
    }
    QVector<QDoubleSpinBox *> sizes;
    for (int index = 0; index < fields.size(); ++index) {
        sizes.append(makeSpin(parameters.size[index], fields.at(index).minimum));
        form->addRow(fields.at(index).label, sizes.last());
    }
    const PreviewScope scope(preview.define ? preview.viewport : nullptr, dialog, form, preview.index);
    const auto current = [&, planeBox] {
        PrimitiveParameters values = parameters;
        values.plane = planeBox->currentIndex();
        for (int axis = 0; axis < 3; ++axis) values.origin[axis] = origin[axis]->value();
        for (int index = 0; index < sizes.size(); ++index) values.size[index] = sizes.at(index)->value();
        return values;
    };
    if (preview.define) {
        const auto refresh = [&scope, &preview, current] { scope.request(preview.define(current())); };
        QObject::connect(planeBox, &QComboBox::currentIndexChanged, &dialog, refresh);
        for (QDoubleSpinBox *spin : origin) QObject::connect(spin, &QDoubleSpinBox::valueChanged, &dialog, refresh);
        for (QDoubleSpinBox *spin : sizes) QObject::connect(spin, &QDoubleSpinBox::valueChanged, &dialog, refresh);
        refresh();
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const auto read = [&] {
        parameters.plane = planeBox->currentIndex();
        for (int axis = 0; axis < 3; ++axis) parameters.origin[axis] = origin[axis]->value();
        for (int index = 0; index < sizes.size(); ++index) parameters.size[index] = sizes.at(index)->value();
    };
    if (apply)
        return runFunctionPanel(qobject_cast<QMainWindow *>(parent), preview.viewport, dialog, form, buttons, [&] {
            read();
            return apply(parameters);
        });
    if (dialog.exec() != QDialog::Accepted) return false;
    read();
    return true;
}

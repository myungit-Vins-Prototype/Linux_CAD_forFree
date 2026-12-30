#include <QGroupBox>
#include <QVBoxLayout>
#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_operation_illustration.h"
#include "cad_drawing_browser.h"
#include "cad_drawing_window.h"
#include "cad_toolbar.h"
#include "cad_curve_extract.h"

#include "kernel/fk_cancel.h"
#include "kernel/fk_precision.h"
#include "fk_helix.h"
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
#include "cad_extrude.h"
#include "cad_sketch_refs.h"
#include "cad_forge.h"
#include "cad_display_cache.h"
#include "cad_shape_analysis.h"
#include "fk_curve_ops.h"
#include "cad_overlay_renderer.h"
#include <array>
#include <atomic>
#include <set>
#include "fk_classify.h"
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



bool helixDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                 bool allowPick, const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<SketchObject> &sketches = viewport->sketches();
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    struct Base {
        int source = 0, sketch = -1, curve = -1, body = -1;
        EdgePoint point;
        double faceHeight = 0.0;
    };
    QVector<Base> bases;
    QStringList labels;
    for (int s = 0; s < sketches.size(); ++s)
        for (int c = 0; c < sketches.at(s).curves.size(); ++c) {
            const CurveObject &curve = sketches.at(s).curves.at(c);
            const bool circle = curve.tool == DrawingTool::Circle && curve.controlPoints.size() >= 2;
            const bool arc = curve.tool == DrawingTool::Arc && curve.controlPoints.size() >= 3;
            if (!circle && !arc) continue;
            const double r = std::hypot(curve.controlPoints.at(1).x() - curve.controlPoints.at(0).x(), curve.controlPoints.at(1).y() - curve.controlPoints.at(0).y());
            bases.append({0, s, c, -1, {}});
            labels.append(QStringLiteral("%1: %2 %3 (R %4)%5").arg(sketches.at(s).name, circle ? QStringLiteral("cerchio") : QStringLiteral("arco"))
                              .arg(c + 1).arg(ForgeCad::formatLength(r, 6, true, viewport)).arg(curve.construction ? QStringLiteral(", costruzione") : QString()));
        }
    const auto bodyBase = [&](int body, int source, const EdgePoint &reference) {
        Base base{source, -1, -1, body, reference};
        const auto &shape = bodies.at(body).forgeBody;
        if (source == 2 && shape && reference.geometry == int(ForgeCad::Kernel::SurfaceType::Revolution)) {
            try {
                const auto face = ForgeCad::resolveFaceReference(*shape, reference, std::numeric_limits<double>::max());
                base.faceHeight = ForgeCad::Kernel::revolutionFaceHelixHeight(*shape, face);
            } catch (const std::exception &) {
                // L'anteprima restituisce la diagnostica del riferimento o del rifilo.
            }
        }
        return base;
    };
    const auto bodyBaseLabel = [&](const Base &base) {
        const QString label = base.source == 1 ? QStringLiteral("Spigolo circolare")
            : base.point.subshape >= 0 ? QStringLiteral("Faccia F%1").arg(base.point.subshape) : QStringLiteral("Faccia");
        return QStringLiteral("%1 di %2").arg(label, bodies.at(base.body).name);
    };
    int current = -1;
    int pickedBase = -1;
    if (initial.helix.source != 0 && initial.firstBody >= 0 && initial.firstBody < bodies.size()) {
        const auto base = bodyBase(initial.firstBody, initial.helix.source, initial.helix.reference);
        bases.prepend(base);
        labels.prepend(bodyBaseLabel(base));
        current = pickedBase = 0;
    } else {
        for (int k = 0; k < bases.size(); ++k)
            if (bases.at(k).sketch == initial.sketchIndex && (initial.helix.curve < 0 || bases.at(k).curve == initial.helix.curve)) {
                current = k;
                break;
            }
    }
    if (bases.isEmpty() && !allowPick) {
        QMessageBox::information(window, title, QStringLiteral("Scegli un cerchio o un arco, uno spigolo circolare oppure una faccia di rivoluzione."));
        return false;
    }
    FunctionDialogPanel dialog(window, false);
    dialog.setSizeIdentity(QStringLiteral("helix"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *baseRow = new QWidget(&dialog);
    auto *baseLayout = new QHBoxLayout(baseRow);
    baseLayout->setContentsMargins(0, 0, 0, 0);
    auto *baseBox = new QComboBox(baseRow);
    baseBox->setObjectName(QStringLiteral("helixBase"));
    baseBox->setPlaceholderText(QStringLiteral("Seleziona la base"));
    baseBox->addItems(labels);
    baseBox->setCurrentIndex(current);
    baseLayout->addWidget(baseBox, 1);
    QPushButton *pickButton = nullptr;
    if (allowPick) {
        pickButton = new QPushButton(QStringLiteral("Scegli nella vista..."), baseRow);
        pickButton->setObjectName(QStringLiteral("helixBasePick"));
        pickButton->setToolTip(QStringLiteral("Scegli uno spigolo circolare o una faccia cilindrica, conica o di rivoluzione"));
        baseLayout->addWidget(pickButton);
    }
    auto *typeBox = new QComboBox(&dialog);
    typeBox->addItems({QStringLiteral("Elica"), QStringLiteral("Spirale piana (di Archimede)")});
    typeBox->setCurrentIndex(initial.helix.spiral ? 1 : 0);
    auto *modeBox = new QComboBox(&dialog);
    modeBox->addItems({QStringLiteral("Passo e giri"), QStringLiteral("Altezza e giri"), QStringLiteral("Altezza e passo")});
    modeBox->setCurrentIndex(qBound(0, initial.helix.mode, 2));
    const auto spin = [&dialog](double value, double lo, double hi, int decimals, const QString &suffix = QString()) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(decimals);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setSuffix(suffix);
        return box;
    };
    auto *pitchBox = spin(initial.helix.pitch, 1e-6, 1e6, 6);
    auto *turnsBox = spin(initial.helix.turns, 1e-3, 1e5, 4);
    turnsBox->setLengthMeasurement(false);
    auto *heightBox = spin(initial.helix.height, 1e-6, 1e6, 6);
    heightBox->setObjectName(QStringLiteral("helixHeight"));
    auto *taperBox = spin(initial.helix.taper, -89.0, 89.0, 4, QStringLiteral("°"));
    taperBox->setToolTip(QStringLiteral("Elica conica: positivo = il raggio cresce lungo l'asse. Sulla faccia di un cono vale quella della faccia."));
    auto *startBox = spin(initial.helix.startAngle, -360.0, 360.0, 4, QStringLiteral("°"));
    startBox->setToolTip(QStringLiteral("Base da schizzo: 0° verso X, 90° verso Y (quadrante superiore), anche invertendo l'asse. Spigolo o faccia: dall'asse X del modello proiettato."));
    auto *leftBox = new QCheckBox(QStringLiteral("Sinistrorsa (senso orario guardando lungo l'asse)"), &dialog);
    leftBox->setChecked(initial.helix.leftHanded);
    auto *reverseBox = new QCheckBox(QStringLiteral("Inverti la direzione dell'asse"), &dialog);
    reverseBox->setChecked(initial.helix.reverse);
    auto *pitchLabel = new QLabel(QStringLiteral("Passo:"), &dialog);
    auto *heightLabel = new QLabel(QStringLiteral("Altezza:"), &dialog);
    auto *modeLabel = new QLabel(QStringLiteral("Definizione:"), &dialog);
    auto *taperLabel = new QLabel(QStringLiteral("Conicita':"), &dialog);
    form->addRow(QStringLiteral("Base:"), baseRow);
    form->addRow(QStringLiteral("Tipo:"), typeBox);
    form->addRow(modeLabel, modeBox);
    form->addRow(pitchLabel, pitchBox);
    form->addRow(QStringLiteral("Giri:"), turnsBox);
    form->addRow(heightLabel, heightBox);
    form->addRow(taperLabel, taperBox);
    form->addRow(QStringLiteral("Angolo di partenza:"), startBox);
    form->addRow(QString(), leftBox);
    form->addRow(QString(), reverseBox);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *confirm = buttons->button(QDialogButtonBox::Ok);
    const PreviewScope scope(viewport, dialog, form, replaced);
    const auto currentDefinition = [&] {
        ExtrusionObject d = initial;
        d.operation = -1;
        d.feature = BodyFeature::Helix;
        if (baseBox->currentIndex() >= 0 && baseBox->currentIndex() < bases.size()) {
            const Base &b = bases.at(baseBox->currentIndex());
            d.helix.source = b.source;
            if (b.source == 0) {
                d.sketchIndex = b.sketch;
                d.helix.curve = b.curve;
                d.firstBody = -1;
                d.plane = sketches.value(b.sketch).plane;
            } else {
                d.firstBody = b.body;
                d.helix.reference = b.point;
                d.sketchIndex = -1;
            }
        }
        d.helix.spiral = typeBox->currentIndex() == 1;
        d.helix.mode = modeBox->currentIndex();
        d.helix.pitch = pitchBox->value();
        d.helix.turns = turnsBox->value();
        d.helix.height = heightBox->value();
        d.helix.taper = taperBox->value();
        d.helix.startAngle = startBox->value();
        d.helix.leftHanded = leftBox->isChecked();
        d.helix.reverse = reverseBox->isChecked();
        return d;
    };
    bool updating = false;
    bool picking = false;
    const auto refresh = [&] {
        if (updating) return;
        updating = true;
        const bool hasBase = baseBox->currentIndex() >= 0;
        baseBox->setEnabled(!picking && !bases.isEmpty() && (replaced < 0 || initial.helix.source == 0));
        confirm->setEnabled(hasBase && !picking);
        dialog.setActiveStep(picking ? pickButton : nullptr, QStringLiteral("Base elica"));
        if (pickButton)
            pickButton->setText(picking ? QStringLiteral("Termina selezione") : QStringLiteral("Scegli nella vista..."));
        const Base base = bases.value(baseBox->currentIndex());
        GeometryRef mark;
        if (base.source == 2) {
            mark.kind = 5;
            mark.index = base.body;
            mark.point = base.point;
        }
        viewport->setReferenceMarks(mark.kind == 5 ? QVector<GeometryRef>{mark} : QVector<GeometryRef>{});
        const bool followsFace = base.source == 2
            && base.point.geometry == int(ForgeCad::Kernel::SurfaceType::Revolution);
        if (followsFace) typeBox->setCurrentIndex(0);
        typeBox->setEnabled(!followsFace);
        const bool spiral = typeBox->currentIndex() == 1;
        const int mode = spiral ? 0 : modeBox->currentIndex();
        modeBox->setEnabled(!spiral);
        taperBox->setEnabled(!spiral && !followsFace);
        taperLabel->setVisible(!followsFace);
        taperBox->setVisible(!followsFace);
        heightBox->setEnabled(!spiral && !followsFace && mode != 0);
        turnsBox->setEnabled(spiral || (followsFace ? mode == 1 : mode != 2));
        pitchBox->setEnabled(spiral || mode != 1);
        pitchLabel->setText(spiral ? QStringLiteral("Passo (crescita del raggio per giro):") : QStringLiteral("Passo (per giro):"));
        heightBox->setToolTip(followsFace ? QStringLiteral("Altezza calcolata dalla faccia selezionata") : QString());
        if (followsFace) {
            if (base.faceHeight > 0.0) {
                heightBox->setValue(base.faceHeight);
                if (mode == 1) pitchBox->setValue(base.faceHeight / turnsBox->value());
                else turnsBox->setValue(base.faceHeight / pitchBox->value());
            }
        } else if (!spiral) {
            // Il valore che il modo non usa si ricava dagli altri due.
            if (mode == 0) heightBox->setValue(pitchBox->value() * turnsBox->value());
            if (mode == 1) pitchBox->setValue(heightBox->value() / turnsBox->value());
            if (mode == 2) turnsBox->setValue(heightBox->value() / pitchBox->value());
        }
        updating = false;
        if (picking)
            scope.label->setText(QStringLiteral("Seleziona una faccia o uno spigolo circolare nella vista."));
        else if (hasBase)
            scope.request(currentDefinition());
        else
            scope.label->setText(QStringLiteral("Scegli una base per calcolare l’anteprima."));
    };
    QObject::connect(baseBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(typeBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(modeBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    for (QDoubleSpinBox *box : {pitchBox, turnsBox, heightBox, taperBox, startBox}) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    for (QCheckBox *box : {leftBox, reverseBox}) QObject::connect(box, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (pickButton) {
        const auto stopPicking = [&] {
            viewport->endEdgePick(true);
            picking = false;
            refresh();
        };
        QObject::connect(pickButton, &QPushButton::clicked, &dialog, [&, stopPicking] {
            if (picking) {
                stopPicking();
                return;
            }
            const auto error = viewport->beginHelixPick();
            if (!error.isEmpty()) {
                viewport->endEdgePick(true);
                scope.label->setText(error);
                return;
            }
            picking = true;
            viewport->setEdgePickPanelKeyCallbacks(stopPicking, stopPicking);
            refresh();
        });
        viewport->setHelixPickCallback([&](int body, int source, EdgePoint point) {
            const auto base = bodyBase(body, source, point);
            {
                const QSignalBlocker guard(baseBox);
                if (pickedBase < 0) {
                    pickedBase = bases.size();
                    bases.append(base);
                    baseBox->addItem(bodyBaseLabel(base));
                } else {
                    bases[pickedBase] = base;
                    baseBox->setItemText(pickedBase, bodyBaseLabel(base));
                }
                baseBox->setCurrentIndex(pickedBase);
            }
            picking = false;
            refresh();
        });
        QObject::connect(&dialog, &QDialog::finished, &dialog, [&] {
            if (picking)
                viewport->endEdgePick(true);
            viewport->setEdgePickPanelKeyCallbacks({}, {});
            viewport->setHelixPickCallback({});
        });
    }
    form->addRow(buttons);
    refresh();
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, [&] { return apply(currentDefinition()); });
    viewport->setReferenceMarks({});
    return accepted;
}

bool datumDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                        const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<ForgeCad::DatumMode> &modes = ForgeCad::datumModes();
    ExtrusionObject definition = initial;
    definition.feature = BodyFeature::DatumPlane;
    definition.operation = -1;
    DatumParameters &d = definition.datum;
    d.mode = qBound(0, d.mode, int(modes.size()) - 1);
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("datum-plane"));
    dialog.setObjectName(QStringLiteral("datumPlaneDialog"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *diagram = new ForgeCad::Gui::OperationIllustration(QStringLiteral("datum-plane"), &dialog);
    diagram->setFixedHeight(150);
    form->addRow(diagram);
    auto *modeBox = new QComboBox(&dialog);
    for (const ForgeCad::DatumMode &mode : modes) modeBox->addItem(mode.name);
    modeBox->setObjectName(QStringLiteral("datumMode"));
    modeBox->setCurrentIndex(d.mode);
    form->addRow(QStringLiteral("Tipo:"), modeBox);
    QVector<QLabel *> refLabels;
    QVector<QPushButton *> refButtons;
    QVector<QToolButton *> clearButtons;
    QVector<QWidget *> refRows;
    for (int k = 0; k < 3; ++k) {
        auto *label = new QLabel(&dialog);
        auto *button = new QPushButton(&dialog);
        button->setObjectName(QStringLiteral("datumReferencePick%1").arg(k + 1));
        button->setToolTip(QStringLiteral("Scegli di nuovo nella vista"));
        auto *row = new QWidget(&dialog);
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto *clear = new QToolButton(row);
        clear->setObjectName(QStringLiteral("datumReferenceClear%1").arg(k + 1));
        clear->setText(QStringLiteral("×"));
        clear->setToolTip(QStringLiteral("Rimuovi il riferimento"));
        clear->setAccessibleName(QStringLiteral("Rimuovi riferimento %1").arg(k + 1));
        line->addWidget(button, 1);
        line->addWidget(clear);
        form->addRow(label, row);
        clearButtons.append(clear);
        refRows.append(row);
        refLabels.append(label);
        refButtons.append(button);
    }
    const auto spin = [&dialog](double value, double lo, double hi, const QString &suffix) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setSuffix(suffix);
        return box;
    };
    auto *distanceBox = spin(std::abs(d.distance), 0.0, 1e6, QString());
    auto *angleBox = spin(std::abs(d.angle), 0.0, 360.0, QStringLiteral(" °"));
    distanceBox->setObjectName(QStringLiteral("datumDistance"));
    angleBox->setObjectName(QStringLiteral("datumAngle"));
    for (auto *box : {distanceBox, angleBox}) {
        box->setAbsoluteInput(true);
        box->setKeyboardTracking(false);
    }
    auto *reverse = new QPushButton(ForgeCad::commandIcon(QStringLiteral("reverseDirection")), QStringLiteral("Inverti il verso"), &dialog);
    reverse->setObjectName(QStringLiteral("datumReverse"));
    reverse->setCheckable(true);
    QDoubleSpinBox *sizeBox = spin(d.size, 0.0, 1e6, QString());
    sizeBox->setSpecialValueText(QStringLiteral("automatica"));
    auto *onCurveBox = new QCheckBox(QStringLiteral("Il piano passa per il punto della curva piu' vicino"), &dialog);
    onCurveBox->setChecked(d.onCurve);
    auto *flipBox = new QCheckBox(QStringLiteral("Inverti la normale"), &dialog);
    flipBox->setChecked(d.flip);
    flipBox->setToolTip(QStringLiteral("Inverte il verso della freccia N e della normale del piano."));
    form->addRow(QStringLiteral("Distanza:"), distanceBox);
    form->addRow(QStringLiteral("Angolo:"), angleBox);
    form->addRow(QString(), reverse);
    form->addRow(QString(), onCurveBox);
    form->addRow(QString(), flipBox);
    form->addRow(wrappedNote(QStringLiteral("La freccia N mostra la normale durante la definizione del piano. "
                                           "Inverti la normale ne cambia il verso nell'anteprima."), &dialog));
    form->addRow(QStringLiteral("Misura a video (mezzo lato):"), sizeBox);
    auto *status = new FunctionMessage(&dialog);
    status->setObjectName(QStringLiteral("datumStatus"));
    status->setMinimumWidth(280);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);

    int active = -1;  // riferimento in scelta nella vista
    const auto roles = [&] { return modes.at(d.mode).roles; };
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    std::function<void()> refresh;
    refresh = [&] {
        const ForgeCad::DatumMode &mode = modes.at(d.mode);
        const bool linked = d.hasOffsetPoint();
        const auto label = [&](int slot) {
            return mode.distance && slot == 1 ? QStringLiteral("Punto facoltativo:") : mode.labels.at(slot);
        };
        for (int k = 0; k < 3; ++k) {
            const bool used = k < mode.roles.size() || (mode.distance && k == 1);
            form->setRowVisible(refRows.at(k), used);
            if (!used) continue;
            refLabels.at(k)->setText(label(k));
            const GeometryRef ref = d.refs.value(k);
            clearButtons.at(k)->setEnabled(ref.kind >= 0);
            QString text = ref.kind >= 0 ? ForgeCad::geometryRefText(ref, viewport->sketches(), viewport->extrusions()) : QStringLiteral("(da scegliere)");
            if (mode.distance && k == 1 && !linked) text = QStringLiteral("Aggancia un punto");
            if (k == active) text = QStringLiteral("▶ ") + text + QStringLiteral("  - clicca nella vista");
            refButtons.at(k)->setText(text);
        }
        form->setRowVisible(reverse, mode.distance || mode.angle);
        form->setRowVisible(distanceBox, mode.distance);
        distanceBox->setReadOnly(linked);
        distanceBox->setToolTip(linked ? QStringLiteral("Rimuovi il punto con × per modificare la distanza.") : QString());
        form->setRowVisible(angleBox, mode.angle);
        form->setRowVisible(onCurveBox, mode.onCurve);
        QVector<GeometryRef> marks;
        bool complete = true;
        for (int k = 0; k < mode.roles.size(); ++k) {
            if (d.refs.at(k).kind >= 0) marks.append(d.refs.at(k));
            else complete = false;
        }
        if (linked) marks.append(d.refs.at(1));
        viewport->setReferenceMarks(marks);
        const auto syncValue = [&] {
            auto *box = mode.angle ? angleBox : distanceBox;
            const double value = mode.angle ? d.angle : d.distance;
            const QSignalBlocker blockValue(box), blockDirection(reverse);
            if (linked) box->setMaximum(qMax(1e6, std::abs(value)));
            box->setValue(std::abs(value));
            reverse->setChecked(linked ? d.oppositePoint : std::signbit(value));
            reverse->setText(reverse->isChecked() ? QStringLiteral("Verso invertito") : QStringLiteral("Inverti il verso"));
        };
        syncValue();
        if (!complete) {
            viewport->clearFeatureHandle();
            viewport->setDatumPreview(false, {}, d.size, replaced);
            setStatus(active >= 0 ? QStringLiteral("Clicca nella vista: %1 (Esc nella vista: annulla la scelta; trascinando lontano dagli oggetti la vista ruota)")
                                        .arg(label(active).chopped(1).toLower())
                                  : QStringLiteral("Scegli i riferimenti che mancano (pulsanti qui sopra)."),
                      false);
            return;
        }
        SketchFrame frame;
        QString error;
        ForgeCad::DatumHandle handle;
        const bool dimension = mode.distance || mode.angle;
        const bool ok = viewport->previewDatum(d, replaced, frame, &error, dimension ? &handle : nullptr);
        viewport->setDatumPreview(ok, frame, d.size, replaced);
        if (ok && linked) {
            d.distance = handle.distance;
            syncValue();
        }
        if (ok && dimension && active < 0) {
            viewport->setFeatureHandle(definition, [&](double value) {
                if (d.hasOffsetPoint()) return;
                (modes.at(d.mode).angle ? d.angle : d.distance) = value;
                refresh();
            }, &handle);
        } else viewport->clearFeatureHandle();
        if (mode.distance && active == 1)
            setStatus(QStringLiteral("Aggancia un punto, un vertice, un punto medio o un centro nella vista."), false);
        else if (ok)
            setStatus(QStringLiteral("Piano per (%1, %2, %3), normale (%4, %5, %6).")
                          .arg(frame.origin[0], 0, 'g', 6).arg(frame.origin[1], 0, 'g', 6).arg(frame.origin[2], 0, 'g', 6)
                          .arg(frame.normal[0], 0, 'g', 6).arg(frame.normal[1], 0, 'g', 6).arg(frame.normal[2], 0, 'g', 6),
                      false);
        else setStatus(error, true);
    };
    const auto pick = [&](int slot) {
        active = slot;
        if (slot >= 0) {
            const int role = d.mode == 0 && slot == 1 ? ForgeCad::DatumRolePoint | ForgeCad::kMeasureSnapRole : roles().at(slot);
            const QString error = viewport->beginReferencePick(role, replaced);
            if (!error.isEmpty()) {
                active = -1;
                setStatus(error, true);
                return;
            }
        } else {
            viewport->cancelReferencePick();
        }
        dialog.setActiveStep(slot < 0 ? nullptr : refButtons.at(slot),
                             slot < 0 ? QString() : d.mode == 0 && slot == 1 ? QStringLiteral("Punto di distanza")
                                                                              : modes.at(d.mode).labels.at(slot));
        refresh();
    };
    const auto pickMissing = [&] {
        for (int k = 0; k < roles().size(); ++k)
            if (d.refs.at(k).kind < 0) return pick(k);
        pick(-1);
        auto *editor = modes.at(d.mode).distance && !d.hasOffsetPoint() ? distanceBox : modes.at(d.mode).angle ? angleBox : nullptr;
        if (editor) {
            editor->setFocus(Qt::OtherFocusReason);
            editor->selectAll();
        }
    };
    // I riferimenti che non valgono per il tipo nuovo si tolgono.
    const auto fitRefs = [&] {
        const QVector<int> r = roles();
        d.refs.resize(d.hasOffsetPoint() ? 2 : r.size());
        for (int k = 0; k < r.size(); ++k)
            if (d.refs.at(k).kind >= 0 && !(ForgeCad::geometryRefRoles(d.refs.at(k), viewport->sketches()) & r.at(k))) d.refs[k] = GeometryRef();
    };
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            if (picked && d.mode == 0 && active == 1) {
                if (ref.kind == ForgeCad::kGeometryRefEdgeMidpoint || ref.kind == ForgeCad::kGeometryRefEdgeCenter) {
                    ref.element.kind = ref.kind == ForgeCad::kGeometryRefEdgeCenter ? ForgeCad::kDatumEdgeCenter : ForgeCad::kDatumEdgeMidpoint;
                    ref.kind = 4;
                }
                d.refs.resize(2);
                d.refs[1] = ref;
                d.oppositePoint = false;
                pickMissing();
            } else if (picked && active >= 0 && active < d.refs.size()) {
                d.refs[active] = ref;
                active = -1;
                pickMissing();
            } else pick(-1);
        });
    };
    for (int k = 0; k < 3; ++k) {
        QObject::connect(refButtons.at(k), &QPushButton::clicked, &dialog, [&, k] { pick(k); });
        QObject::connect(clearButtons.at(k), &QToolButton::clicked, &dialog, [&, k] {
            if (d.mode == 0 && k == 1) {
                d.refs.resize(1);
                d.oppositePoint = false;
            } else d.refs[k] = GeometryRef();
            pick(-1);
        });
    }
    QObject::connect(modeBox, &QComboBox::currentIndexChanged, &dialog, [&](int mode) {
        viewport->cancelReferencePick();
        active = -1;
        if (mode == 0) d.refs.resize(1);
        d.oppositePoint = false;
        d.mode = mode;
        fitRefs();
        pickMissing();
    });
    QObject::connect(reverse, &QPushButton::clicked, &dialog, [&] {
        if (d.hasOffsetPoint()) d.oppositePoint = !d.oppositePoint;
        else if (modes.at(d.mode).angle) d.angle = -d.angle;
        else d.distance = -d.distance;
        refresh();
    });
    QObject::connect(distanceBox, &QDoubleSpinBox::valueChanged, &dialog, [&](double v) {
        if (!d.hasOffsetPoint()) d.distance = std::copysign(v, d.distance);
        refresh();
    });
    QObject::connect(angleBox, &QDoubleSpinBox::valueChanged, &dialog, [&](double v) {
        d.angle = std::copysign(v, d.angle);
        refresh();
    });
    QObject::connect(sizeBox, &QDoubleSpinBox::valueChanged, &dialog, [&](double v) { d.size = v; refresh(); });
    QObject::connect(onCurveBox, &QCheckBox::toggled, &dialog, [&](bool on) { d.onCurve = on; refresh(); });
    QObject::connect(flipBox, &QCheckBox::toggled, &dialog, [&](bool on) { d.flip = on; refresh(); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        for (int k = 0; k < roles().size(); ++k) {
            if (d.refs.at(k).kind >= 0) continue;
            pick(k);
            return QStringLiteral("Completa la scelta dei riferimenti del piano.");
        }
        if (modes.at(d.mode).distance && !d.hasOffsetPoint()) distanceBox->interpretText();
        if (modes.at(d.mode).angle) angleBox->interpretText();
        return apply(definition);
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        installPicker();
        fitRefs();
        pickMissing();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->clearFeatureHandle();
    viewport->clearDatumPreview();
    return accepted;
}

bool sketchPatternDialog(QWidget *parent, CadViewport *viewport, int kind) {
    const SketchObject *sketch = viewport->activeSketchObject();
    const QString titles[3] = {QStringLiteral("Ripetizione lineare nello schizzo"), QStringLiteral("Ripetizione circolare nello schizzo"),
                               QStringLiteral("Specchio nello schizzo")};
    if (!sketch) {
        QMessageBox::information(parent, titles[kind], QStringLiteral("Entra in modalita' schizzo e seleziona le entita' da ripetere."));
        return false;
    }
    const QVector<SketchElementSelection> selection = viewport->sketchSelection();
    if (selection.isEmpty()) {
        QMessageBox::information(parent, titles[kind], QStringLiteral("Seleziona prima le entita' da ripetere (clic, Maiusc+clic per aggiungerne)."));
        return false;
    }
    QVector<int> segments;  // segmenti selezionati: possibili riferimenti
    QVector<QPointF> centers;
    QStringList centerNames;
    for (const SketchElementSelection &element : selection) {
        if (element.kind == 0) segments.append(element.index);
        if (element.kind == 1 && element.index < sketch->curves.size()) {
            const CurveObject &curve = sketch->curves.at(element.index);
            if ((curve.tool == DrawingTool::Circle || curve.tool == DrawingTool::Arc || curve.tool == DrawingTool::Polygon
                 || curve.tool == DrawingTool::Ellipse) && !curve.controlPoints.isEmpty()) {
                centers.append(curve.controlPoints.first());
                centerNames.append(QStringLiteral("Centro della curva %1").arg(element.index + 1));
            }
        }
    }
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sketch-pattern-%1").arg(kind));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(titles[kind]);
    auto *form = dialog.createScrollableForm();
    form->addRow(wrappedNote(QStringLiteral("%1 entita' selezionate. Un segmento scelto come riferimento non si ripete.").arg(selection.size()), &dialog));
    const auto spin = [&dialog](double value, double lo, double hi, const QString &suffix = QString()) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setSuffix(suffix);
        return box;
    };
    const auto countSpin = [&dialog](int value) {
        auto *box = new QSpinBox(&dialog);
        box->setRange(1, 1000);
        box->setValue(value);
        return box;
    };
    // Direzione: asse X, asse Y, angolo, o lungo un segmento selezionato.
    struct DirectionRow {
        QComboBox *box = nullptr;
        QDoubleSpinBox *angle = nullptr;
        QCheckBox *flip = nullptr;
    };
    const auto directionRow = [&](const QString &label, int initial) {
        DirectionRow row;
        row.box = new QComboBox(&dialog);
        row.box->addItems({QStringLiteral("Asse X del piano"), QStringLiteral("Asse Y del piano"), QStringLiteral("Angolo dall'asse X")});
        for (int segment : segments) row.box->addItem(QStringLiteral("Lungo il segmento %1").arg(segment + 1));
        row.box->setCurrentIndex(initial);
        row.angle = spin(0.0, -360.0, 360.0, QStringLiteral(" °"));
        row.flip = new QCheckBox(QStringLiteral("Inverti"), &dialog);
        auto *line = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(line);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(row.box, 1);
        layout->addWidget(row.angle);
        layout->addWidget(row.flip);
        form->addRow(label, line);
        return row;
    };
    // Direzione e segmento di riferimento (-1 nessuno); `ref` la retta dello schizzo da cui viene (asse o segmento).
    const auto direction = [&](const DirectionRow &row, int &reference, ConstraintRef *ref = nullptr) {
        const int index = row.box->currentIndex();
        QPointF d(1.0, 0.0);
        reference = -1;
        if (ref) *ref = index == 0 ? ConstraintRef{2, 1, -1} : index == 1 ? ConstraintRef{2, 2, -1} : index >= 3 ? ConstraintRef{0, segments.at(index - 3), -1} : ConstraintRef();
        if (index == 1) d = QPointF(0.0, 1.0);
        else if (index == 2) d = QPointF(std::cos(row.angle->value() * M_PI / 180.0), std::sin(row.angle->value() * M_PI / 180.0));
        else if (index >= 3) {
            reference = segments.at(index - 3);
            SketchSegment segment;
            if (viewport->activeSegment(reference, segment)) d = segment.second - segment.first;
        }
        return row.flip->isChecked() ? -d : d;
    };
    DirectionRow first, second;
    QSpinBox *count = nullptr, *count2 = nullptr;
    QDoubleSpinBox *spacing = nullptr, *spacing2 = nullptr, *angle = nullptr;
    QCheckBox *useSecond = nullptr, *spread = nullptr;
    QComboBox *centerBox = nullptr, *axisBox = nullptr;
    QDoubleSpinBox *centerX = nullptr, *centerY = nullptr;
    const QVector<QPointF> points = viewport->selectedSketchPoints();
    const QVector<ConstraintRef> pointRefs = viewport->selectedSketchPointRefs();
    QVector<ConstraintRef> centerRefs;
    for (const SketchElementSelection &element : selection)
        if (element.kind == 1 && element.index < sketch->curves.size()) {
            const CurveObject &curve = sketch->curves.at(element.index);
            if ((curve.tool == DrawingTool::Circle || curve.tool == DrawingTool::Arc || curve.tool == DrawingTool::Polygon
                 || curve.tool == DrawingTool::Ellipse) && !curve.controlPoints.isEmpty())
                centerRefs.append({1, element.index, 0});
        }
    if (kind == 0) {
        first = directionRow(QStringLiteral("Direzione:"), 0);
        count = countSpin(3);
        spacing = spin(10.0, -1e6, 1e6);
        form->addRow(QStringLiteral("Istanze:"), count);
        form->addRow(QStringLiteral("Passo:"), spacing);
        useSecond = new QCheckBox(QStringLiteral("Seconda direzione (griglia)"), &dialog);
        form->addRow(QString(), useSecond);
        second = directionRow(QStringLiteral("Direzione 2:"), 1);
        count2 = countSpin(2);
        spacing2 = spin(10.0, -1e6, 1e6);
        form->addRow(QStringLiteral("Istanze 2:"), count2);
        form->addRow(QStringLiteral("Passo 2:"), spacing2);
    } else if (kind == 1) {
        centerBox = new QComboBox(&dialog);
        centerBox->addItem(QStringLiteral("Origine del piano"));
        for (int k = 0; k < points.size(); ++k) centerBox->addItem(QStringLiteral("Punto scelto %1 (Ctrl+clic)").arg(k + 1));
        centerBox->addItems(centerNames);
        centerBox->addItem(QStringLiteral("Coordinate"));
        centerBox->setCurrentIndex(!points.isEmpty() ? 1 : !centers.isEmpty() ? 1 : 0);
        centerX = spin(0.0, -1e6, 1e6);
        centerY = spin(0.0, -1e6, 1e6);
        centerX->setPrefix(QStringLiteral("X "));
        centerY->setPrefix(QStringLiteral("Y "));
        auto *line = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(line);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(centerX);
        layout->addWidget(centerY);
        form->addRow(QStringLiteral("Centro:"), centerBox);
        form->addRow(QString(), line);
        count = countSpin(6);
        angle = spin(360.0, -360.0, 360.0, QStringLiteral(" °"));
        spread = new QCheckBox(QStringLiteral("Angolo totale (istanze distribuite; 360 = giro intero)"), &dialog);
        spread->setChecked(true);
        form->addRow(QStringLiteral("Istanze:"), count);
        form->addRow(QStringLiteral("Angolo:"), angle);
        form->addRow(QString(), spread);
    } else {
        axisBox = new QComboBox(&dialog);
        axisBox->addItems({QStringLiteral("Asse X del piano"), QStringLiteral("Asse Y del piano")});
        for (int segment : segments) axisBox->addItem(QStringLiteral("Segmento %1").arg(segment + 1));
        const auto axis = std::find_if(segments.cbegin(), segments.cend(), [sketch](int segment) {
            return ForgeCad::isAxisReference(*sketch, {0, segment, -1});
        });
        axisBox->setCurrentIndex(axis != segments.cend() ? 2 + int(axis - segments.cbegin())
                                                        : (segments.isEmpty() ? 1 : 2));
        form->addRow(QStringLiteral("Retta di simmetria:"), axisBox);
    }
    auto *parametricBox = new QCheckBox(QStringLiteral("Parametrica: le copie seguono le entita' di partenza"), &dialog);
    parametricBox->setChecked(true);
    auto *dimensionBox = new QCheckBox(kind == 1 ? QStringLiteral("Quota l'angolo (definisce le copie)") : QStringLiteral("Quota i passi (definiscono le copie)"), &dialog);
    dimensionBox->setChecked(true);
    form->addRow(QString(), parametricBox);
    if (kind != 2) form->addRow(QString(), dimensionBox);
    else dimensionBox->hide();
    auto *status = new FunctionMessage(&dialog);
    form->addRow(QStringLiteral("Anteprima:"), status);
    const auto current = [&] {
        ForgeCad::SketchPattern pattern;
        pattern.kind = kind;
        pattern.parametric = parametricBox->isChecked();
        pattern.dimensioned = dimensionBox->isChecked();
        int excluded = -1;
        if (kind == 0) {
            int reference = -1, reference2 = -1;
            pattern.direction = direction(first, reference, &pattern.directionRef);
            pattern.count = count->value();
            pattern.spacing = spacing->value();
            pattern.count2 = useSecond->isChecked() ? count2->value() : 1;
            pattern.direction2 = direction(second, reference2, &pattern.direction2Ref);
            pattern.spacing2 = spacing2->value();
            excluded = reference >= 0 ? reference : useSecond->isChecked() ? reference2 : -1;
        } else if (kind == 1) {
            const int index = centerBox->currentIndex();
            if (index == 0) pattern.center = QPointF(0, 0), pattern.centerRef = {2, 0, -1};
            else if (index <= points.size()) pattern.center = points.at(index - 1), pattern.centerRef = pointRefs.value(index - 1);
            else if (index <= points.size() + centers.size())
                pattern.center = centers.at(index - 1 - points.size()), pattern.centerRef = centerRefs.value(index - 1 - points.size());
            else pattern.center = QPointF(centerX->value(), centerY->value());
            pattern.count = count->value();
            pattern.angle = angle->value();
            pattern.spread = spread->isChecked();
        } else {
            const int index = axisBox->currentIndex();
            pattern.axisPoint = QPointF(0, 0);
            pattern.axisDirection = index == 0 ? QPointF(1, 0) : QPointF(0, 1);
            pattern.axisRef = {2, index == 0 ? 1 : 2, -1};
            if (index >= 2) {
                excluded = segments.at(index - 2);
                pattern.axisRef = {0, excluded, -1};
                SketchSegment segment;
                if (viewport->activeSegment(excluded, segment)) {
                    pattern.axisPoint = segment.first;
                    pattern.axisDirection = segment.second - segment.first;
                }
            }
        }
        return std::pair{pattern, excluded};
    };
    const auto refresh = [&] {
        if (kind == 0) {
            for (const DirectionRow *row : {&first, &second}) row->angle->setEnabled(row->box->currentIndex() == 2);
            for (QWidget *w : {static_cast<QWidget *>(second.box), static_cast<QWidget *>(second.angle), static_cast<QWidget *>(second.flip),
                               static_cast<QWidget *>(count2), static_cast<QWidget *>(spacing2)})
                w->setEnabled(useSecond->isChecked());
            if (useSecond->isChecked()) second.angle->setEnabled(second.box->currentIndex() == 2);
        }
        if (kind == 1) {
            const bool custom = centerBox->currentIndex() == centerBox->count() - 1;
            centerX->setEnabled(custom);
            centerY->setEnabled(custom);
        }
        const auto [pattern, excluded] = current();
        const QString error = viewport->previewSketchPattern(pattern, excluded);
        setFunctionMessageRole(status, error.isEmpty() ? FunctionMessageRole::Information : FunctionMessageRole::Error);
        status->setText(error.isEmpty() ? QStringLiteral("le copie in arancio nella vista") : error);
    };
    for (QComboBox *box : {first.box, second.box, centerBox, axisBox})
        if (box) QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, refresh);
    for (QDoubleSpinBox *box : {first.angle, second.angle, spacing, spacing2, angle, centerX, centerY})
        if (box) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    for (QSpinBox *box : {count, count2})
        if (box) QObject::connect(box, &QSpinBox::valueChanged, &dialog, refresh);
    for (QCheckBox *box : {first.flip, second.flip, useSecond, spread, parametricBox})
        if (box) QObject::connect(box, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(parametricBox, &QCheckBox::toggled, dimensionBox, &QWidget::setEnabled);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    refresh();
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, [&] {
        const auto [pattern, excluded] = current();
        return viewport->applySketchPattern(pattern, excluded);
    });
    viewport->clearSketchPatternPreview();
    return applied;
}

bool sketchDivideDialog(QWidget *parent, CadViewport *viewport) {
    const QString title = QStringLiteral("Dividi in parti uguali");
    if (!viewport->activeSketchObject()) {
        QMessageBox::information(parent, title, QStringLiteral("Apri uno schizzo per dividere una curva."));
        return false;
    }
    static int lastParts = 3;
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sketch-divide"));
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    form->addRow(wrappedNote(QStringLiteral("Seleziona un segmento, un cerchio, un arco, una spline o una NURBS. "
                                           "I tagli seguono la curva. Riapri questo comando per cambiare il numero di parti."), &dialog));
    auto *count = new QSpinBox(&dialog);
    count->setRange(2, ForgeCad::kMaxSketchDivisionParts);
    count->setValue(lastParts);
    form->addRow(QStringLiteral("Numero di parti"), count);
    auto *status = new FunctionMessage(&dialog);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    const auto selected = [&] {
        const auto entities = viewport->patternEntities(-1);
        return entities.size() == 1 ? entities.front() : ForgeCad::SketchEntity{};
    };
    ForgeCad::SketchEntity previous;
    const auto refresh = [&] {
        const auto *sketch = viewport->activeSketchObject();
        const auto entity = selected();
        const bool valid = sketch && entity.kind >= 0;
        const auto *division = valid ? sketch->divisionFor(entity.kind, entity.index) : nullptr;
        if (previous.kind != entity.kind || previous.index != entity.index) {
            previous = entity;
            const QSignalBlocker blocker(count);
            if (division) count->setValue(division->parts.size());
            dialog.setWindowTitle(division ? QStringLiteral("Modifica divisione") : title);
        }
        const auto preview = valid ? ForgeCad::previewSketchDivision(*sketch, entity, count->value())
                                   : ForgeCad::SketchDivisionPreview{};
        viewport->setSketchDivisionPreview(preview.cuts);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(valid && preview.error.isEmpty());
        setFunctionMessageRole(status, preview.error.isEmpty() ? FunctionMessageRole::Information : FunctionMessageRole::Error);
        if (!valid) status->setText(QStringLiteral("Scegli una sola entità nello schizzo."));
        else if (!preview.error.isEmpty()) status->setText(preview.error);
        else status->setText(QStringLiteral("Lunghezza di ogni parte   %1").arg(ForgeCad::formatLength(preview.partLength, 6, true, viewport)));
    };
    QObject::connect(count, &QSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    viewport->setDrawingTool(DrawingTool::Select);
    viewport->setSketchEditSelectionCallback(refresh);
    refresh();
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, [&] {
        count->interpretText();
        const auto entity = selected();
        const QString error = viewport->applySketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
            auto result = ForgeCad::divideSketchEntity(work, entity, count->value(), created);
            if (result.error.isEmpty()) {
                const auto solved = ForgeCad::solveSketch(work);
                if (!solved.ok) result.error = solved.error;
            }
            return result;
        });
        if (error.isEmpty()) lastParts = count->value();
        return error;
    });
    viewport->setSketchEditSelectionCallback({});
    return applied;
}

bool sketchOffsetDialog(QWidget *parent, CadViewport *viewport) {
    const QString title = QStringLiteral("Offset entita'");
    if (!viewport->activeSketchObject()) {
        QMessageBox::information(parent, title, QStringLiteral("Entra in modalita' schizzo e seleziona le entita' da copiare a distanza."));
        return false;
    }
    static ForgeCad::SketchOffset last;
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sketch-offset"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *selectionLabel = wrappedNote(QString(), &dialog);
    form->addRow(selectionLabel);
    auto *distanceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    distanceBox->setDecimals(6);
    distanceBox->setRange(0.0, 100000.0);
    distanceBox->setValue(last.distance);
    distanceBox->setKeyboardTracking(false);
    auto *reverseButton = new QPushButton(ForgeCad::commandIcon(QStringLiteral("reverseDirection")), QStringLiteral("Inverti il verso"), &dialog);
    reverseButton->setCheckable(true);
    reverseButton->setChecked(last.reverse);
    reverseButton->setToolTip(QStringLiteral("Le catene chiuse vanno verso l'esterno, quelle aperte a sinistra: acceso, dall'altra parte"));
    auto *bothBox = new QCheckBox(QStringLiteral("Dalle due parti"), &dialog);
    bothBox->setChecked(last.bothSides);
    auto *roundBox = new QCheckBox(QStringLiteral("Archi negli angoli convessi (altrimenti spigoli vivi)"), &dialog);
    roundBox->setChecked(last.roundCorners);
    auto *constructionBox = new QCheckBox(QStringLiteral("Entita' di partenza di costruzione"), &dialog);
    constructionBox->setChecked(last.construction);
    auto *dimensionBox = new QCheckBox(QStringLiteral("Mantieni la quota di offset"), &dialog);
    dimensionBox->setChecked(true);
    form->addRow(QStringLiteral("Distanza:"), distanceBox);
    form->addRow(dimensionBox);
    form->addRow(QString(), reverseButton);
    form->addRow(QString(), bothBox);
    form->addRow(QString(), roundBox);
    form->addRow(QString(), constructionBox);
    form->addRow(wrappedNote(QStringLiteral("Segmenti e archi restano esatti (paralleli e concentrici); spline ed ellissi diventano "
                                           "curve approssimate entro 1e-7."), &dialog));
    auto *status = new FunctionMessage(&dialog);
    form->addRow(status);
    const auto current = [&] {
        ForgeCad::SketchOffset offset;
        offset.distance = distanceBox->value();
        offset.dimensioned = dimensionBox->isChecked();
        offset.reverse = reverseButton->isChecked();
        offset.bothSides = bothBox->isChecked();
        offset.roundCorners = roundBox->isChecked();
        offset.construction = constructionBox->isChecked();
        return offset;
    };
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    const auto refresh = [&] {
        const int count = viewport->sketchSelection().size();
        selectionLabel->setText(QStringLiteral("%1 entita' selezionate — clic su curve o bordi del modello per aggiungere; clic di nuovo per togliere. Riquadro per le entita' dello schizzo.").arg(count));
        reverseButton->setEnabled(!bothBox->isChecked());
        const QString error = count ? viewport->previewSketchOffset(current()) : QString();
        if (!count) viewport->clearSketchPatternPreview();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(count > 0 && error.isEmpty());
        setFunctionMessageRole(status, error.isEmpty() ? FunctionMessageRole::Information : FunctionMessageRole::Error);
        status->setText(!count ? QStringLiteral("Seleziona curve dello schizzo o bordi del modello. I bordi saranno copiati come riferimenti di costruzione.")
                             : error.isEmpty() ? QStringLiteral("le copie in arancio nella vista") : error);
    };
    QObject::connect(distanceBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(reverseButton, &QPushButton::toggled, &dialog, refresh);
    for (QCheckBox *box : {bothBox, roundBox, constructionBox, dimensionBox}) QObject::connect(box, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    viewport->setDrawingTool(DrawingTool::Select);
    viewport->setSketchEditSelectionCallback(refresh, true);
    refresh();
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, [&] {
        const ForgeCad::SketchOffset offset = current();
        const QString error = viewport->applySketchOffset(offset);
        if (error.isEmpty()) last = offset;
        return error;
    });
    viewport->setSketchEditSelectionCallback({});
    viewport->clearSketchPatternPreview();
    return applied;
}

bool sketchMoveDialog(QWidget *parent, CadViewport *viewport) {
    const QString title = QStringLiteral("Sposta entita'");
    const SketchObject *sketch = viewport->activeSketchObject();
    if (!sketch) {
        QMessageBox::information(parent, title, QStringLiteral("Entra in modalita' schizzo e seleziona le entita' da spostare."));
        return false;
    }
    const QVector<SketchElementSelection> selection = viewport->sketchSelection();
    if (selection.isEmpty()) {
        QMessageBox::information(parent, title, QStringLiteral("Seleziona prima le entita' (clic, Maiusc+clic o il riquadro)."));
        return false;
    }
    // Centro del riquadro delle entita' scelte (punti esatti, non i campioni).
    QRectF box;
    const auto add = [&box](const QPointF &p) { box = box.isNull() ? QRectF(p, QSizeF(0, 0)) : box.united(QRectF(p, QSizeF(0, 0))); };
    for (const SketchElementSelection &element : selection) {
        if (element.kind == 0 && element.index >= 0 && element.index < sketch->segments.size()) {
            add(sketch->segments.at(element.index).first);
            add(sketch->segments.at(element.index).second);
        } else if (element.kind == 1 && element.index >= 0 && element.index < sketch->curves.size()) {
            for (const QPointF &p : sketch->curves.at(element.index).controlPoints) add(p);
        }
    }
    const QPointF selectionCenter = box.center();
    const QVector<QPointF> points = viewport->selectedSketchPoints();
    static ForgeCad::SketchMove last;
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sketch-move"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    form->addRow(wrappedNote(QStringLiteral("%1 entita' selezionate. Prima la rotazione attorno al centro (antiorario), poi la traslazione. "
                                            "Le entita' spostate perdono i vincoli che non valgono piu' (verso le entita' rimaste ferme, fissi).")
                                 .arg(selection.size()), &dialog));
    const auto spin = [&dialog](double value, double lo, double hi, const QString &prefix, bool lengthMeasure = true) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setLengthMeasurement(lengthMeasure);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setPrefix(prefix);
        box->setKeyboardTracking(false);
        return box;
    };
    const auto pair = [&dialog](QWidget *a, QWidget *b) {
        auto *row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(a);
        layout->addWidget(b);
        return row;
    };
    QDoubleSpinBox *dx = spin(last.translation.x(), -1e6, 1e6, QStringLiteral("ΔX ")), *dy = spin(last.translation.y(), -1e6, 1e6, QStringLiteral("ΔY "));
    QDoubleSpinBox *angleBox = spin(last.angle, -360.0, 360.0, QString(), false);
    angleBox->setSuffix(QStringLiteral(" °"));
    const QPointF center = points.isEmpty() ? selectionCenter : points.first();
    QDoubleSpinBox *cx = spin(center.x(), -1e6, 1e6, QStringLiteral("X ")), *cy = spin(center.y(), -1e6, 1e6, QStringLiteral("Y "));
    auto *centerBox = new QComboBox(&dialog);
    centerBox->addItem(QStringLiteral("Centro della selezione"));
    centerBox->addItem(QStringLiteral("Origine"));
    if (!points.isEmpty()) centerBox->addItem(QStringLiteral("Punto scelto (Ctrl+clic)"));
    centerBox->addItem(QStringLiteral("Coordinate"));
    centerBox->setCurrentIndex(points.isEmpty() ? 0 : 2);
    auto *copyBox = new QCheckBox(QStringLiteral("Copia (le entita' di partenza restano)"), &dialog);
    copyBox->setChecked(last.copy);
    form->addRow(QStringLiteral("Traslazione:"), pair(dx, dy));
    form->addRow(QStringLiteral("Rotazione:"), angleBox);
    form->addRow(QStringLiteral("Centro:"), centerBox);
    form->addRow(QString(), pair(cx, cy));
    form->addRow(QString(), copyBox);
    auto *status = new FunctionMessage(&dialog);
    form->addRow(status);
    const auto current = [&] {
        ForgeCad::SketchMove move;
        move.translation = QPointF(dx->value(), dy->value());
        move.angle = angleBox->value();
        move.center = QPointF(cx->value(), cy->value());
        move.copy = copyBox->isChecked();
        return move;
    };
    const auto refresh = [&] {
        const QString error = viewport->previewSketchMove(current());
        setFunctionMessageRole(status, error.isEmpty() ? FunctionMessageRole::Information : FunctionMessageRole::Error);
        status->setText(error.isEmpty() ? QStringLiteral("la posizione nuova in arancio nella vista") : error);
    };
    QObject::connect(centerBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        const QString choice = centerBox->currentText();
        const bool manual = choice == QStringLiteral("Coordinate");
        QPointF c(cx->value(), cy->value());
        if (choice == QStringLiteral("Centro della selezione")) c = selectionCenter;
        else if (choice == QStringLiteral("Origine")) c = QPointF();
        else if (!manual && !points.isEmpty()) c = points.first();
        {
            const QSignalBlocker bx(cx), by(cy);
            cx->setValue(c.x());
            cy->setValue(c.y());
        }
        cx->setEnabled(manual);
        cy->setEnabled(manual);
        refresh();
    });
    cx->setEnabled(false);
    cy->setEnabled(false);
    for (QDoubleSpinBox *box : {dx, dy, angleBox, cx, cy}) QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(copyBox, &QCheckBox::toggled, &dialog, refresh);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    refresh();
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, [&] {
        for (QDoubleSpinBox *box : {dx, dy, angleBox, cx, cy}) box->interpretText();
        const ForgeCad::SketchMove move = current();
        const QString error = viewport->applySketchMove(move);
        if (error.isEmpty()) last = move;
        return error;
    });
    viewport->clearSketchPatternPreview();
    return applied;
}

bool spatialSketchDialog(QMainWindow *window,CadViewport *viewport,const QString &title,int replaced,
    const ExtrusionObject &initial,const std::function<QString(const ExtrusionObject &)> &apply,
    const std::function<QString(const ExtrusionObject &, const QHash<int, QVector<int>> &)> &applyWithNodeMaps) {
    ExtrusionObject definition=initial;definition.feature=BodyFeature::SpatialSketch;definition.operation=-1;definition.sketchIndex=-1;
    auto &p=definition.spatialSketch;
    if(p.entities.isEmpty()){SpatialCurve3D e;e.id=p.nextId++;p.entities.append(e);}
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("spatial-sketch"), {QStringLiteral("spatialSketchDialog")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setObjectName(QStringLiteral("spatialSketchDialog"));
    dialog.setWindowTitle(title);
    auto *form=dialog.createScrollableForm();
    auto *entities=new QComboBox(&dialog);entities->setObjectName(QStringLiteral("spatialEntities"));
    auto *newLine=new QPushButton(QStringLiteral("Nuova polilinea"),&dialog),*newSpline=new QPushButton(QStringLiteral("Nuova spline"),&dialog);
    newLine->setObjectName(QStringLiteral("spatialNewLine"));newSpline->setObjectName(QStringLiteral("spatialNewSpline"));
    auto *newBridge = new QPushButton(QStringLiteral("Spline ponte"), &dialog);
    newBridge->setObjectName(QStringLiteral("spatialNewBridge"));
    auto *removeEntity=new QPushButton(QStringLiteral("Elimina entita'"),&dialog);
    removeEntity->setObjectName(QStringLiteral("spatialRemoveEntity"));
    auto *kind=new QComboBox(&dialog);kind->addItems({QStringLiteral("Polilinea"),QStringLiteral("Spline interpolante")});
    kind->setObjectName(QStringLiteral("spatialCurveKind"));
    auto *closed=new QCheckBox(QStringLiteral("Chiusa"),&dialog);closed->setObjectName(QStringLiteral("spatialClosed"));
    auto *points=new QTableWidget(0,3,&dialog);points->setObjectName(QStringLiteral("spatialPoints"));
    points->viewport()->setProperty("numericCellEditors",true);
    points->setHorizontalHeaderLabels({QStringLiteral("X"),QStringLiteral("Y"),QStringLiteral("Z")});
    points->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);points->setSelectionBehavior(QAbstractItemView::SelectRows);
    points->setSelectionMode(QAbstractItemView::SingleSelection);points->setMinimumHeight(150);
    std::array<ForgeCad::ExpressionSpinBox*,3> xyz;
    for(int i=0;i<3;++i){xyz[i]=new ForgeCad::ExpressionSpinBox(&dialog);xyz[i]->setDecimals(9);xyz[i]->setRange(-1e9,1e9);xyz[i]->setObjectName(QStringLiteral("spatial%1").arg(QStringLiteral("XYZ")[i]));}
    auto *addXYZ=new QPushButton(QStringLiteral("Aggiungi punto XYZ"),&dialog);addXYZ->setObjectName(QStringLiteral("spatialAddXYZ"));
    auto *changePoint=new QPushButton(QStringLiteral("Aggiorna punto selezionato"),&dialog);
    auto *removePoint=new QPushButton(QStringLiteral("Elimina punto selezionato"),&dialog);
    removePoint->setObjectName(QStringLiteral("spatialRemovePoint"));
    auto *plane=new QComboBox(&dialog);plane->setObjectName(QStringLiteral("spatialPlane"));
    plane->addItems({QStringLiteral("Vista, attraverso l'ultimo punto"),QStringLiteral("XY: profondita' Z"),QStringLiteral("XZ: profondita' Y"),QStringLiteral("YZ: profondita' X")});
    auto *depth=new ForgeCad::ExpressionSpinBox(&dialog);depth->setObjectName(QStringLiteral("spatialDepth"));depth->setDecimals(9);depth->setRange(-1e9,1e9);
    auto *snap=new QCheckBox(QStringLiteral("Aggancia ai punti esistenti"),&dialog);snap->setChecked(true);
    auto *draw=new QPushButton(QStringLiteral("Inserisci punti nella vista"),&dialog);draw->setObjectName(QStringLiteral("spatialDraw"));configurePickStep(draw);
    auto *undo=new QPushButton(QStringLiteral("Annulla modifica"),&dialog),*redo=new QPushButton(QStringLiteral("Ripristina modifica"),&dialog);
    undo->setObjectName(QStringLiteral("spatialUndo"));redo->setObjectName(QStringLiteral("spatialRedo"));
    form->addRow(QStringLiteral("Entità"),entities);
    form->addRow(newLine,newSpline);
    form->addRow(newBridge,removeEntity);
    form->addRow(undo,redo);
    auto *freeCurve = new QWidget(&dialog);
    auto *freeForm = new QFormLayout(freeCurve);
    freeForm->setContentsMargins(0, 0, 0, 0);
    freeForm->addRow(QStringLiteral("Tipo"),kind);freeForm->addRow(closed);freeForm->addRow(points);
    for(int i=0;i<3;++i)freeForm->addRow(QStringLiteral("%1").arg(QStringLiteral("XYZ")[i]),xyz[i]);
    freeForm->addRow(addXYZ);freeForm->addRow(changePoint);freeForm->addRow(removePoint);
    freeForm->addRow(QStringLiteral("Piano temporaneo"),plane);freeForm->addRow(QStringLiteral("Profondità"),depth);freeForm->addRow(draw);
    freeForm->addRow(wrappedNote(QStringLiteral("Clic: aggiungi un punto. Trascina con il destro: ruota; tasto centrale: sposta la vista. "
        "Esc interrompe l'inserimento. Puoi cambiare piano e profondita' per ogni punto, oppure modificare XYZ nella tabella. "
        "Le curve non sono vincolate al piano temporaneo."),&dialog));
    form->addRow(freeCurve);
    auto *bridgePanel = new QWidget(&dialog);
    auto *bridgeLayout = new QVBoxLayout(bridgePanel);
    bridgeLayout->setContentsMargins(0, 0, 0, 0);
    struct EndControls {
        QComboBox *mode;
        QPushButton *pick;
        QDoubleSpinBox *position, *influence;
        QCheckBox *tangent, *curvature, *reverse;
    };
    enum BridgeMode { EdgeEndpoint, Node, VertexThenEdge, PointOnEdge };
    std::array<EndControls, 2> controls;
    const std::array<QString, 2> endLabels{QStringLiteral("Inizio"), QStringLiteral("Fine")};
    for (int side = 0; side < 2; ++side) {
        auto *group = new QGroupBox(endLabels[side], bridgePanel);
        auto *endForm = new QFormLayout(group);
        auto &c = controls[side];
        const auto suffix = QString::number(side);
        c.mode = new QComboBox(group);
        c.mode->setObjectName(QStringLiteral("spatialBridgeMode") + suffix);
        c.mode->addItems({QStringLiteral("Bordo → vertice vicino"), QStringLiteral("Nodo"),
                          QStringLiteral("Vertice → bordo tangente"), QStringLiteral("Punto sul bordo")});
        c.pick = new QPushButton(group);
        c.pick->setObjectName(QStringLiteral("spatialBridgePick") + suffix);
        c.position = new QDoubleSpinBox(group);
        c.position->setObjectName(QStringLiteral("spatialBridgePosition") + suffix);
        c.position->setRange(0., 100.);
        c.position->setDecimals(9);
        c.position->setSuffix(QStringLiteral(" %"));
        c.tangent = new QCheckBox(QStringLiteral("Tangenza"), group);
        c.tangent->setObjectName(QStringLiteral("spatialBridgeTangent") + suffix);
        c.curvature = new QCheckBox(QStringLiteral("Continuità di curvatura (C2)"), group);
        c.curvature->setObjectName(QStringLiteral("spatialBridgeC2") + suffix);
        c.reverse = new QCheckBox(QStringLiteral("Inverti tangente"), group);
        c.reverse->setObjectName(QStringLiteral("spatialBridgeReverse") + suffix);
        c.influence = new QDoubleSpinBox(group);
        c.influence->setObjectName(QStringLiteral("spatialBridgeInfluence") + suffix);
        c.influence->setRange(.005, 4.);
        c.influence->setDecimals(4);
        c.influence->setSingleStep(.025);
        endForm->addRow(c.mode, c.pick);
        endForm->addRow(QStringLiteral("Posizione sul tratto"), c.position);
        endForm->addRow(c.tangent);
        endForm->addRow(c.curvature);
        endForm->addRow(c.reverse);
        endForm->addRow(QStringLiteral("Influenza maniglia"), c.influence);
        bridgeLayout->addWidget(group);
    }
    form->addRow(bridgePanel);
    form->addRow(snap);
    auto *status=new FunctionMessage(&dialog);form->addRow(status);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    auto scope=std::make_unique<PreviewScope>(viewport,dialog,form,replaced);
    // Provenienza dei nodi separata dalla definizione persistente: anche un
    // nodo eliminato e riaggiunto nelle stesse coordinate ha identità nuova.
    QHash<int, QVector<int>> nodeOrigins;
    for (const auto &entity : p.entities) {
        auto &origins = nodeOrigins[entity.id];
        for (int i = 0; i < entity.points.size(); ++i) origins.append(i);
    }
    // Al rientro nel pannello il verso salvato è già parte della definizione.
    // Durante la creazione l'orientamento resta automatico finché l'utente lo modifica.
    QSet<QPair<int, int>> manualDirections;
    for (const auto &entity : p.entities) if (entity.bridge)
        for (int side = 0; side < 2; ++side)
            if (ForgeCad::spatialBridgeUsesCurve((*entity.bridge)[side])) manualDirections.insert({entity.id, side});
    // Una modifica intermedia può rendere il tratto non rappresentabile.
    // Riparti dall'ultima scelta esplicita, senza concatenare frazioni arrotondate
    // o usare una campata mancante come base della modifica successiva.
    struct LocalAttachment {
        SpatialCurve3D source;
        QVector<int> nodes;
        int localNode, piece;
        double position;

        void apply(SpatialBridgeEnd &end, const SpatialCurve3D &current) const {
            end.localNode = localNode;
            end.piece = piece;
            end.position = position;
            ForgeCad::remapSpatialBridgeCurveEnd(end, source, current, nodes);
        }
    };
    using Attachments = QHash<QPair<int, int>, LocalAttachment>;
    Attachments attachments;
    struct EditSnapshot {
        SpatialSketchParameters parameters;
        Attachments attachments;
        QHash<int, QVector<int>> origins;
        QSet<QPair<int, int>> directions;
    };
    QVector<EditSnapshot> undos,redos;
    std::optional<EditSnapshot> dragBefore;
    int active=0, pickingSide=-1;
    const int owner = replaced < 0 ? viewport->historyPosition() : replaced;
    ForgeCad::SpatialBridgeSources localSources;
    std::function<void()> refresh;
    std::function<void(int, std::optional<SpatialBridgeEnd>)> beginBridgePick;
    const auto bridge = [&]() -> SpatialBridge * {
        if (active < 0 || active >= p.entities.size() || !p.entities[active].bridge) return nullptr;
        return &*p.entities[active].bridge;
    };
    const auto stopBridgePick = [&] {
        viewport->cancelReferencePick();
        viewport->setReferencePickCallback({});
        viewport->setSpatialBridgeSources(nullptr);
        if (pickingSide >= 0) dialog.setActiveStep(nullptr);
        pickingSide = -1;
        status->clear();
    };
    const auto syncBridgeModes = [&] {
        const auto *value = bridge();
        if (!value) return;
        for (int side = 0; side < 2; ++side) {
            const auto &end = (*value)[side];
            const QSignalBlocker blocker(controls[side].mode);
            const bool curve = ForgeCad::spatialBridgeUsesCurve(end);
            const auto mode = end.selected() && !curve ? Node
                : curve && end.position > 0. && end.position < 1. ? PointOnEdge : EdgeEndpoint;
            controls[side].mode->setCurrentIndex(mode);
        }
    };
    const auto complete = [](const SpatialCurve3D &entity) {
        return entity.bridge ? (*entity.bridge)[0].selected() && (*entity.bridge)[1].selected()
                             : entity.points.size() >= (entity.closed ? 3 : 2);
    };
    const auto updateLocalSources = [&] {
        localSources.clear();
        SpatialSketchParameters preceding;
        preceding.nextId = p.nextId;
        for (int i = 0; i < active; ++i) if (complete(p.entities[i])) preceding.entities.append(p.entities[i]);
        if (!preceding.entities.isEmpty())
            localSources = ForgeCad::spatialSketchSourcesForEdit(preceding, owner, viewport->sketches(), viewport->extrusions());
    };
    const auto snapshot = [&] { return EditSnapshot{p, attachments, nodeOrigins, manualDirections}; };
    const auto cancelBridgeDrag = [&] {
        if (!dragBefore) return false;
        p = std::move(dragBefore->parameters);
        dragBefore.reset();
        viewport->setSpatialBridgeHandles({});
        return true;
    };
    const auto remember=[&]{cancelBridgeDrag();undos.append(snapshot());redos.clear();};
    const auto configure=[&]{
        const QVector<SpatialPoint> nodes=active>=0 && active<p.entities.size()?p.entities[active].points:QVector<SpatialPoint>{};
        viewport->configureSpatialDrawing(plane->currentIndex(),depth->value(),nodes.isEmpty()?SpatialPoint{}:nodes.last(),nodes,snap->isChecked());
    };
    refresh=[&]{
        active=qBound(0,active,qMax(0,int(p.entities.size())-1));
        const QSignalBlocker be(entities),bk(kind),bc(closed),bp(points);
        entities->clear();
        for (const auto &e : p.entities) {
            if (e.bridge) entities->addItem(QStringLiteral("Spline ponte %1").arg(e.id));
            else entities->addItem(QStringLiteral("%1 %2 (%3 punti)").arg(e.spline?QStringLiteral("Spline"):QStringLiteral("Polilinea")).arg(e.id).arg(e.points.size()));
        }
        entities->setCurrentIndex(p.entities.isEmpty()?-1:active);points->setRowCount(0);
        if(!p.entities.isEmpty()){
            const auto &e=p.entities[active];kind->setCurrentIndex(e.spline?1:0);closed->setChecked(e.closed);points->setRowCount(e.points.size());
            for(int row=0;row<e.points.size();++row){const auto &q=e.points[row];const double v[3]={q.x,q.y,q.z};
                for(int col=0;col<3;++col)points->setItem(row,col,new QTableWidgetItem(ForgeCad::formatLength(v[col],9,false, &dialog)));}
        }
        kind->setEnabled(!p.entities.isEmpty());closed->setEnabled(!p.entities.isEmpty());undo->setEnabled(!undos.isEmpty());redo->setEnabled(!redos.isEmpty());
        configure();
        const auto *data = bridge();
        if (data) draw->setChecked(false);
        freeCurve->setVisible(!data);
        bridgePanel->setVisible(data != nullptr);
        bool handlesAvailable = false;
        if (data) {
            updateLocalSources();
            for (int side = 0; side < 2; ++side) {
                const auto &end = (*data)[side];
                const bool curve = ForgeCad::spatialBridgeUsesCurve(end);
                auto &c = controls[side];
                const QSignalBlocker bp(c.position), bt(c.tangent), bc(c.curvature), br(c.reverse), bi(c.influence);
                QString label = QStringLiteral("Seleziona nella vista…");
                if (end.selected()) label = end.localCurve > 0 ? QStringLiteral("Curva locale %1").arg(end.localCurve)
                    : ForgeCad::geometryRefText(end.source, viewport->sketches(), viewport->extrusions());
                c.pick->setText(label);
                c.position->setValue(100. * end.position);
                c.position->setEnabled(curve && end.piece != std::numeric_limits<int>::max());
                c.tangent->setChecked(curve && end.tangent);
                c.tangent->setEnabled(curve);
                c.curvature->setChecked(end.curvature);
                c.curvature->setEnabled(curve);
                c.reverse->setChecked(end.reverse);
                c.reverse->setEnabled(curve && end.tangent);
                c.influence->setValue(end.influence);
                c.influence->setEnabled(end.selected());
            }
            if ((*data)[0].selected() && (*data)[1].selected()) {
                std::array<ForgeCad::SpatialBridgeHandle, 2> handles;
                if (ForgeCad::buildSpatialBridge(*data, owner, viewport->sketches(), viewport->extrusions(), localSources,
                                                nullptr, &handles)) {
                    const auto onDrag = [&](int side, double influence, bool finished) {
                        auto *value = bridge();
                        if (!value) return;
                        if ((*value)[side].influence != influence) {
                            if (!dragBefore) {
                                dragBefore = snapshot();
                                value = bridge();
                            }
                            (*value)[side].influence = influence;
                            refresh();
                        }
                        if (finished && dragBefore) {
                            const auto &previous = *dragBefore->parameters.entities[active].bridge;
                            if (previous[side].influence != influence) {
                                undos.append(std::move(*dragBefore));
                                redos.clear();
                                undo->setEnabled(true);
                                redo->setEnabled(false);
                            }
                            dragBefore.reset();
                        }
                    };
                    handlesAvailable = true;
                    viewport->setSpatialBridgeHandles(handles, {(*data)[0].influence, (*data)[1].influence}, onDrag);
                }
            }
        }
        if (!handlesAvailable) viewport->setSpatialBridgeHandles({});
        viewport->setSpatialBridgeReferences(data, owner, localSources);
        auto preview=definition;
        // Un punto in corso resta visibile come nodo; non e' ancora una curva.
        for(int i=preview.spatialSketch.entities.size()-1;i>=0;--i)
            if (!complete(preview.spatialSketch.entities[i])) preview.spatialSketch.entities.removeAt(i);
        if(preview.spatialSketch.entities.isEmpty()){
            viewport->clearPreview();
            scope->label->setText(data ? QStringLiteral("seleziona gli estremi del ponte") : QStringLiteral("aggiungi almeno due punti"));
        }
        else scope->request(preview);
    };
    beginBridgePick = [&](int side, std::optional<SpatialBridgeEnd> vertex) {
        if (!bridge()) return;
        if (cancelBridgeDrag()) refresh();
        draw->setChecked(false);
        stopBridgePick();
        const int mode = controls[side].mode->currentIndex();
        const bool pickingVertex = mode == VertexThenEdge && !vertex;
        const int roles = mode == Node || pickingVertex ? ForgeCad::DatumRolePoint : ForgeCad::DatumRoleCurve;
        const auto err = viewport->beginReferencePick(roles, owner);
        if (!err.isEmpty()) { status->setText(err); return; }
        pickingSide = side;
        dialog.setActiveStep(controls[side].pick, side ? QStringLiteral("Fine ponte") : QStringLiteral("Inizio ponte"));
        viewport->setSpatialBridgeSources(&localSources, mode == EdgeEndpoint, vertex, owner);
        if (pickingVertex) status->setText(QStringLiteral("Seleziona il vertice di attacco."));
        else if (vertex) status->setText(QStringLiteral("Seleziona il bordo tangente che termina sul vertice evidenziato."));
        else status->setText(QStringLiteral("Seleziona %1 del ponte nella vista.").arg(side == 0 ? QStringLiteral("l’inizio") : QStringLiteral("la fine")));
        viewport->setReferencePickCallback([&, side, pickingVertex](bool accepted, GeometryRef ref) {
            auto *data = bridge();
            if (!accepted || !data) { stopBridgePick(); status->clear(); return; }
            auto end = (*data)[side];
            const auto previous = end;
            QString reason;
            if (!viewport->spatialBridgeEndFromPick(ref, owner, snap->isChecked(), end, &reason)) {
                stopBridgePick();
                status->setText(reason.isEmpty() ? QStringLiteral("Il riferimento selezionato non è utilizzabile.") : reason);
                return;
            }
            if (pickingVertex) {
                std::array<ForgeCad::Kernel::Vec3, 3> jet;
                if (!ForgeCad::spatialBridgeJet(end, owner, viewport->sketches(), viewport->extrusions(), localSources, jet, &reason)) {
                    stopBridgePick();
                    status->setText(reason);
                    return;
                }
                beginBridgePick(side, end);
                return;
            }
            remember();
            // Riacquisire la definizione mutabile separa lo snapshot Qt per Annulla.
            data = bridge();
            if (ForgeCad::spatialBridgeUsesCurve(previous) && ForgeCad::spatialBridgeUsesCurve(end)) {
                end.tangent = previous.tangent;
                end.curvature = previous.curvature;
                end.reverse = previous.reverse;
            }
            if (!ForgeCad::spatialBridgeUsesCurve(end))
                manualDirections.remove({p.entities.at(active).id, side});
            attachments.remove({p.entities.at(active).id, side});
            (*data)[side] = end;
            std::array<std::array<ForgeCad::Kernel::Vec3, 3>, 2> jets;
            if (ForgeCad::spatialBridgeJet((*data)[0], owner, viewport->sketches(), viewport->extrusions(), localSources, jets[0])
                && ForgeCad::spatialBridgeJet((*data)[1], owner, viewport->sketches(), viewport->extrusions(), localSources, jets[1])) {
                const auto chord = jets[1][0] - jets[0][0];
                const auto scaledDirection = [](ForgeCad::Kernel::Vec3 vector) {
                    const double largest = std::max({std::abs(vector.x()), std::abs(vector.y()), std::abs(vector.z())});
                    if (largest > 0.) {
                        const int exponent = std::ilogb(largest);
                        for (int axis = 0; axis < 3; ++axis) vector[axis] = std::scalbn(vector[axis], -exponent);
                    }
                    return vector;
                };
                for (int i = 0; i < 2; ++i)
                    if ((*data)[i].tangent && (!previous.selected() || i == side)
                        && !manualDirections.contains({p.entities.at(active).id, i}))
                        (*data)[i].reverse = ForgeCad::Kernel::dot(scaledDirection(chord), scaledDirection(jets[i][1])) < 0.;
            }
            const bool next = side == 0 && !(*data)[1].selected();
            stopBridgePick();
            status->clear();
            refresh();
            if (next) beginBridgePick(1, {});
        });
    };
    const auto remapLocalCurveEnds = [&](const SpatialCurve3D &before, int removed = -1) {
        const auto after = p.entities.at(active);
        QVector<int> identity;
        for (auto &entity : p.entities) if (entity.bridge) {
            for (int side = 0; side < 2; ++side) {
                auto &end = entity.bridge->at(side);
                if (end.localCurve != before.id) continue;
                const QPair<int, int> key{entity.id, side};
                auto origin = attachments.find(key);
                if (origin == attachments.end()) {
                    if (identity.isEmpty()) {
                        identity.reserve(before.points.size());
                        for (int i = 0; i < before.points.size(); ++i) identity.append(i);
                    }
                    origin = attachments.insert(key, LocalAttachment{
                        before, identity, end.localNode, end.piece, end.position});
                }
                // Solo le eliminazioni cambiano gli indici esistenti. I nuovi
                // nodi in coda non ereditano l'identità di quelli eliminati.
                if (removed >= 0) {
                    for (int &node : origin->nodes) {
                        if (node == removed) node = -1;
                        else if (node > removed) --node;
                    }
                }
                origin->apply(end, after);
            }
        }
    };
    const auto addPoint=[&](SpatialPoint q){
        if (bridge()) return;
        if (!p.entities.isEmpty() && !p.entities.at(active).points.isEmpty()) {
            const auto &last = p.entities.at(active).points.last();
            const double dx=q.x-last.x,dy=q.y-last.y,dz=q.z-last.z;
            if(dx*dx+dy*dy+dz*dz<1e-18){status->setText(QStringLiteral("Il nuovo punto coincide con l'ultimo."));return;}
        }
        remember();
        if(p.entities.isEmpty()){SpatialCurve3D e;e.id=p.nextId++;p.entities.append(e);active=0;}
        const auto before = p.entities.at(active);
        p.entities[active].points.append(q);nodeOrigins[before.id].append(-1);
        remapLocalCurveEnds(before);
        xyz[0]->setValue(q.x);xyz[1]->setValue(q.y);xyz[2]->setValue(q.z);status->clear();refresh();
    };
    QObject::connect(draw,&QPushButton::toggled,&dialog,[&](bool enabled){
        if(enabled){configure();viewport->setSpatialDrawing(addPoint,[&]{draw->setChecked(false);},replaced);}
        else viewport->setSpatialDrawing({},{});
    });
    const auto newEntity=[&](bool spline){stopBridgePick();remember();
        if(!p.entities.isEmpty() && !bridge() && p.entities[active].points.isEmpty())p.entities[active].spline=spline;
        else {SpatialCurve3D e;e.id=p.nextId++;e.spline=spline;p.entities.append(e);active=p.entities.size()-1;}
        refresh();draw->setChecked(true);
    };
    QObject::connect(newLine,&QPushButton::clicked,&dialog,[&]{newEntity(false);});
    QObject::connect(newSpline,&QPushButton::clicked,&dialog,[&]{newEntity(true);});
    QObject::connect(newBridge, &QPushButton::clicked, &dialog, [&] {
        stopBridgePick();
        draw->setChecked(false);
        remember();
        SpatialCurve3D entity;
        if (!p.entities.isEmpty() && !bridge() && p.entities[active].points.isEmpty()) {
            // Soltanto il segnaposto nuovo può cedere l'ID. Una curva
            // preesistente svuotata può avere riferimenti in altri schizzi.
            const int emptyId = p.entities.at(active).id;
            entity.id = emptyId < initial.spatialSketch.nextId ? p.nextId++ : emptyId;
            p.entities.removeAt(active);
        } else entity.id = p.nextId++;
        entity.spline = true;
        entity.bridge.emplace();
        p.entities.append(entity);
        active = p.entities.size() - 1;
        syncBridgeModes();
        refresh();
        beginBridgePick(0, {});
    });
    for (int side = 0; side < 2; ++side) {
        auto &c = controls[side];
        QObject::connect(c.mode, &QComboBox::currentIndexChanged, &dialog, [&, side] {
            if (pickingSide == side) beginBridgePick(side, {});
        });
        QObject::connect(c.pick, &QPushButton::clicked, &dialog, [&, side] { beginBridgePick(side, {}); });
        const auto edit = [&, side](const std::function<void(SpatialBridgeEnd &)> &change) {
            if (!bridge()) return;
            remember();
            auto &end = (*bridge())[side];
            const auto position = end.position;
            const auto tangent = end.tangent, curvature = end.curvature;
            change(end);
            const QPair<int, int> key{p.entities.at(active).id, side};
            if (position != end.position) {
                attachments.remove(key);
            } else if (tangent != end.tangent || curvature != end.curvature) {
                const auto origin = attachments.constFind(key);
                if (origin != attachments.cend()) {
                    for (const auto &curve : std::as_const(p.entities)) {
                        if (curve.id != end.localCurve) continue;
                        origin->apply(end, curve);
                        break;
                    }
                }
            }
            refresh();
        };
        QObject::connect(c.position, &QDoubleSpinBox::valueChanged, &dialog, [edit](double value) {
            edit([value](SpatialBridgeEnd &end) { end.position = value / 100.; });
        });
        QObject::connect(c.influence, &QDoubleSpinBox::valueChanged, &dialog, [edit](double value) {
            edit([value](SpatialBridgeEnd &end) { end.influence = value; });
        });
        QObject::connect(c.tangent, &QCheckBox::toggled, &dialog, [edit](bool checked) {
            edit([checked](SpatialBridgeEnd &end) { end.tangent = checked; if (!checked) end.curvature = false; });
        });
        QObject::connect(c.curvature, &QCheckBox::toggled, &dialog, [edit](bool checked) {
            edit([checked](SpatialBridgeEnd &end) { end.curvature = checked; if (checked) end.tangent = true; });
        });
        QObject::connect(c.reverse, &QCheckBox::toggled, &dialog, [&, side, edit](bool checked) {
            edit([&](SpatialBridgeEnd &end) {
                end.reverse = checked;
                manualDirections.insert({p.entities.at(active).id, side});
            });
        });
    }
    QObject::connect(entities,&QComboBox::currentIndexChanged,&dialog,[&](int index){if(index>=0){
        stopBridgePick();
        cancelBridgeDrag();
        viewport->setSpatialBridgeHandles({});
        active=index;
        syncBridgeModes();
        refresh();
    }});
    QObject::connect(removeEntity, &QPushButton::clicked, &dialog, [&] {
        if (p.entities.isEmpty()) return;
        stopBridgePick();
        remember();
        viewport->setSpatialBridgeHandles({});
        p.entities.removeAt(active);
        refresh();
        syncBridgeModes();
    });
    QObject::connect(kind,&QComboBox::currentIndexChanged,&dialog,[&](int index){if(!p.entities.isEmpty()){
        remember();
        const auto before = p.entities.at(active);
        p.entities[active].spline = index == 1;
        remapLocalCurveEnds(before);
        refresh();
    }});
    QObject::connect(closed,&QCheckBox::toggled,&dialog,[&](bool value){if(!p.entities.isEmpty()){
        remember();
        const auto before = p.entities.at(active);
        p.entities[active].closed = value;
        remapLocalCurveEnds(before);
        refresh();
    }});
    QObject::connect(addXYZ,&QPushButton::clicked,&dialog,[&]{addPoint({xyz[0]->value(),xyz[1]->value(),xyz[2]->value()});});
    QObject::connect(points,&QTableWidget::itemSelectionChanged,&dialog,[&]{const int row=points->currentRow();
        if(active<p.entities.size() && row>=0 && row<p.entities[active].points.size()){const auto &q=p.entities[active].points[row];xyz[0]->setValue(q.x);xyz[1]->setValue(q.y);xyz[2]->setValue(q.z);}});
    QObject::connect(points,&QTableWidget::cellChanged,&dialog,[&](int row,int col){
        if(active>=p.entities.size() || row<0 || row>=p.entities[active].points.size())return;
        double value;if(!ForgeCad::evaluateExpression(points->item(row,col)->text(),value) || !std::isfinite(value)){
            status->setText(QStringLiteral("Coordinata non valida."));refresh();return;}
        remember();value*=ForgeCad::millimetersPerUnit(viewport->lengthUnit());auto &q=p.entities[active].points[row];
        if(col==0)q.x=value;else if(col==1)q.y=value;else q.z=value;status->clear();refresh();
    });
    QObject::connect(changePoint,&QPushButton::clicked,&dialog,[&]{int row=points->currentRow();if(active<p.entities.size() && row>=0 && row<p.entities[active].points.size()){
        remember();p.entities[active].points[row]={xyz[0]->value(),xyz[1]->value(),xyz[2]->value()};refresh();}});
    QObject::connect(removePoint,&QPushButton::clicked,&dialog,[&]{int row=points->currentRow();if(active<p.entities.size() && row>=0 && row<p.entities[active].points.size()){
        remember();
        const auto before = p.entities.at(active);
        p.entities[active].points.removeAt(row);
        nodeOrigins[before.id].removeAt(row);
        remapLocalCurveEnds(before, row);
        refresh();}});
    const auto restore = [&](EditSnapshot state) {
        p = std::move(state.parameters);
        attachments = std::move(state.attachments);
        nodeOrigins = std::move(state.origins);
        manualDirections = std::move(state.directions);
        refresh();
        syncBridgeModes();
    };
    QObject::connect(undo,&QPushButton::clicked,&dialog,[&]{if(!undos.isEmpty()){
        stopBridgePick();cancelBridgeDrag();redos.append(snapshot());restore(undos.takeLast());}});
    QObject::connect(redo,&QPushButton::clicked,&dialog,[&]{if(!redos.isEmpty()){
        stopBridgePick();cancelBridgeDrag();undos.append(snapshot());restore(redos.takeLast());}});
    QObject::connect(plane,&QComboBox::currentIndexChanged,&dialog,[&](int index){
        SpatialPoint anchor;if(active<p.entities.size() && !p.entities[active].points.isEmpty())anchor=p.entities[active].points.last();
        depth->setValue(index==1?anchor.z:index==2?anchor.y:index==3?anchor.x:0);configure();
    });
    QObject::connect(depth,&QDoubleSpinBox::valueChanged,&dialog,[&]{configure();});
    QObject::connect(snap,&QCheckBox::toggled,&dialog,[&]{configure();});
    auto *undoKey=new QShortcut(QKeySequence::Undo,&dialog),*redoKey=new QShortcut(QKeySequence::Redo,&dialog);
    undoKey->setContext(Qt::WidgetWithChildrenShortcut);redoKey->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(undoKey,&QShortcut::activated,undo,&QPushButton::click);QObject::connect(redoKey,&QShortcut::activated,redo,&QPushButton::click);
    viewport->setSpatialEditHistory([&]{undo->click();},[&]{redo->click();});
    syncBridgeModes();
    refresh();draw->setChecked(bridge() == nullptr);
    const bool accepted=runFunctionPanel(window,viewport,dialog,form,buttons,[&]{
        cancelBridgeDrag();
        QString error;
        ForgeCad::buildSpatialSketch(p, &error, owner, viewport->sketches(), viewport->extrusions());
        if (!error.isEmpty()) return error;
        if (applyWithNodeMaps) {
            QHash<int, QVector<int>> maps;
            for (const auto &original : initial.spatialSketch.entities) {
                QVector<int> map(original.points.size(), -1);
                const auto entity = std::find_if(p.entities.cbegin(), p.entities.cend(),
                    [&](const SpatialCurve3D &current) { return current.id == original.id; });
                if (entity != p.entities.cend()) {
                    const auto origins = nodeOrigins.value(original.id);
                    for (int now = 0; now < origins.size(); ++now)
                        if (origins[now] >= 0 && origins[now] < map.size()) map[origins[now]] = now;
                }
                bool changed = entity == p.entities.cend() || entity->points.size() != original.points.size()
                    || entity->closed != original.closed || entity->spline != original.spline;
                for (int old = 0; old < map.size(); ++old) changed = changed || map[old] != old;
                if (changed) maps.insert(original.id, std::move(map));
            }
            return applyWithNodeMaps(definition, maps);
        }
        return apply(definition);
    });
    stopBridgePick();
    viewport->setSpatialBridgeHandles({});
    viewport->setSpatialBridgeReferences(nullptr, owner, localSources);
    viewport->setSpatialDrawing({},{});
    viewport->setSpatialEditHistory({},{});
    scope.reset();
    return accepted;
}

bool extractedCurveDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced,
    const ExtrusionObject &initial, const std::function<QString(const ExtrusionObject &)> &apply) {
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::ExtractedCurve;
    definition.sketchIndex = -1;
    auto &p = definition.curveExtraction;
    if (replaced < 0) p.view = viewport->curveTrimView();

    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("extracted-curve"), {QStringLiteral("extractedCurveDialog")});
    ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setObjectName(QStringLiteral("extractedCurveDialog"));
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *sourceLabel = new QLabel(&dialog);
    sourceLabel->setWordWrap(true);
    auto *sourceButton = new QPushButton(QStringLiteral("Scegli bordo o curva"), &dialog);
    sourceButton->setObjectName(QStringLiteral("extractSourceButton"));
    configurePickStep(sourceButton);
    auto *joinBox = new QCheckBox(QStringLiteral("Unisci più bordi adiacenti in una curva"), &dialog);
    joinBox->setObjectName(QStringLiteral("extractJoinBox"));
    joinBox->setChecked(!p.sources.isEmpty());
    auto *sourceList = new GeometryReferenceList(dialog, viewport, QStringLiteral("extractSources"));
    auto *removeSource = new QPushButton(QStringLiteral("Rimuovi bordo selezionato"), &dialog);
    removeSource->setObjectName(QStringLiteral("extractRemoveSource"));

    auto *trimBox = new QCheckBox(QStringLiteral("Taglia la curva"), &dialog);
    trimBox->setChecked(p.trimmed);
    auto *toolButton = new QPushButton(QStringLiteral("Scegli o togli linee di taglio"), &dialog);
    toolButton->setObjectName(QStringLiteral("extractToolButton"));
    configurePickStep(toolButton);
    auto *toolList = new GeometryReferenceList(dialog, viewport, QStringLiteral("extractTools"));
    auto *removeTool = new QPushButton(QStringLiteral("Rimuovi linea selezionata"), &dialog);
    auto *modeBox = new QComboBox(&dialog);
    modeBox->addItems({QStringLiteral("Intersezione reale 3D"), QStringLiteral("Proiezione nella vista salvata")});
    modeBox->setCurrentIndex(p.projected ? 1 : 0);
    auto *viewButton = new QPushButton(QStringLiteral("Usa vista corrente"), &dialog);
    auto *sideBox = new QComboBox(&dialog);
    sideBox->addItems({QStringLiteral("Mantieni dall’inizio al taglio"), QStringLiteral("Mantieni dal taglio alla fine")});
    sideBox->setCurrentIndex(p.keepStart ? 0 : 1);
    auto *cutBox = new QComboBox(&dialog);
    cutBox->setObjectName(QStringLiteral("extractCutBox"));
    auto *cutLabel = new QLabel(&dialog);

    form->addRow(QStringLiteral("Sorgente:"), sourceLabel);
    form->addRow(sourceButton);
    form->addRow(joinBox);
    form->addRow(sourceList);
    form->addRow(removeSource);
    form->addRow(trimBox);
    form->addRow(QStringLiteral("Linee di taglio:"), toolList);
    form->addRow(toolButton);
    form->addRow(removeTool);
    form->addRow(QStringLiteral("Metodo:"), modeBox);
    form->addRow(viewButton);
    form->addRow(cutLabel, cutBox);
    form->addRow(QStringLiteral("Parte:"), sideBox);
    auto *status = new FunctionMessage(&dialog);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);

    enum class Pick { None, Source, Tool };
    Pick picking = Pick::None;
    QString trimError;
    QVector<GeometryRef> tools;
    if (p.tool.kind >= 0) tools.append(p.tool);
    tools += p.additionalTools;
    const auto owner = [&] { return replaced < 0 ? int(viewport->extrusions().size()) : replaced; };
    const auto refreshPicker = [&] {
        sourceButton->setChecked(picking == Pick::Source);
        toolButton->setChecked(picking == Pick::Tool);
    };
    const auto stopPick = [&] {
        viewport->cancelReferencePick();
        picking = Pick::None;
        refreshPicker();
    };
    const auto refresh = [&] {
        sourceLabel->setText(p.source.kind < 0 ? QStringLiteral("nessuna curva")
            : ForgeCad::geometryRefText(p.source, viewport->sketches(), viewport->extrusions()));
        sourceList->setReferences(p.sources);
        form->setRowVisible(sourceList, joinBox->isChecked());
        form->setRowVisible(removeSource, joinBox->isChecked());
        sourceButton->setText(joinBox->isChecked() ? QStringLiteral("Scegli o togli bordi adiacenti")
                                                   : QStringLiteral("Scegli bordo o curva"));
        toolList->setReferences(tools);
        for (auto *widget : QList<QWidget *>{toolList, toolButton, removeTool, modeBox, cutBox, sideBox})
            form->setRowVisible(widget, p.trimmed);
        form->setRowVisible(viewButton, p.trimmed && p.projected);
        form->setRowVisible(sideBox, p.trimmed && p.additionalTools.isEmpty());
        const bool multiple = !p.additionalTools.isEmpty();
        cutLabel->setText(multiple ? QStringLiteral("Tratto da conservare:") : QStringLiteral("Intersezione:"));
        refreshPicker();

        auto marks = p.sources.isEmpty() ? QVector<GeometryRef>{p.source} : p.sources;
        if (p.trimmed) marks += tools;
        viewport->setReferenceMarks(marks);
        QVector<double> cuts;
        QVector<ForgeCad::ForgeCurve> kept, discarded;
        trimError.clear();
        if (p.trimmed && p.source.kind >= 0 && !tools.isEmpty()) {
            ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
            kept = ForgeCad::extractCurves3D(p, owner(), viewport->sketches(), viewport->extrusions(),
                                             &trimError, &cuts, &discarded);
        }
        viewport->setCurveTrimPreview(kept, discarded);
        {
            const QSignalBlocker blocked(cutBox);
            cutBox->clear();
            if (!cuts.isEmpty() && multiple) {
                for (int i = 0; i <= cuts.size(); ++i) {
                    const double lo = i == 0 ? 0.0 : cuts.at(i - 1);
                    const double hi = i == cuts.size() ? 1.0 : cuts.at(i);
                    const QString label = i == 0 ? QStringLiteral("Dall’inizio al taglio 1")
                        : i == cuts.size() ? QStringLiteral("Dal taglio %1 alla fine").arg(i)
                        : QStringLiteral("Tra i tagli %1 e %2").arg(i).arg(i + 1);
                    cutBox->addItem(label, 0.5 * (lo + hi));
                }
                cutBox->setCurrentIndex(int(std::upper_bound(cuts.cbegin(), cuts.cend(), p.retainedHint) - cuts.cbegin()));
            } else if (!cuts.isEmpty()) {
                const auto nearest = std::min_element(cuts.cbegin(), cuts.cend(), [&](double a, double b) {
                    return std::abs(a - p.cutHint) < std::abs(b - p.cutHint);
                });
                for (int i = 0; i < cuts.size(); ++i)
                    cutBox->addItem(QStringLiteral("Taglio %1").arg(i + 1), cuts.at(i));
                cutBox->setCurrentIndex(int(nearest - cuts.cbegin()));
            }
        }
        cutBox->setEnabled(cutBox->count() > 0);
        if (p.source.kind < 0 || (p.trimmed && tools.isEmpty())) {
            viewport->clearPreview();
            scope->label->setText(QStringLiteral("scegli i riferimenti"));
        } else if (!trimError.isEmpty()) {
            viewport->clearPreview();
            scope->label->setText(trimError);
        } else {
            scope->request(definition);
        }
    };
    const auto startPick = [&](Pick target) {
        viewport->cancelReferencePick();
        const int roles = target == Pick::Source ? ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine
                                                 : ForgeCad::DatumRoleLine;
        const QString error = viewport->beginReferencePick(roles, replaced);
        picking = error.isEmpty() ? target : Pick::None;
        status->setText(error);
        refreshPicker();
    };
    const auto toggle = [](QVector<GeometryRef> &refs, const GeometryRef &ref) {
        const auto it = std::find_if(refs.begin(), refs.end(), [&](const GeometryRef &r) {
            return r.kind == ref.kind && r.index == ref.index && r.element == ref.element
                && r.point.subshape == ref.point.subshape;
        });
        if (it == refs.end()) refs.append(ref);
        else refs.erase(it);
    };
    const auto updateTools = [&] {
        p.tool = tools.value(0);
        p.additionalTools = tools.mid(1);
        refresh();
    };
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        const Pick target = picking;
        if (!picked || target == Pick::None) {
            stopPick();
            return;
        }
        std::vector<ForgeCad::Kernel::PathSegment> path;
        QString reason;
        if (!ForgeCad::geometryRefPath(ref, owner(), viewport->sketches(), viewport->extrusions(), path, &reason)) {
            startPick(target);
            status->setText(reason);
            return;
        }
        stopPick();
        status->clear();
        if (target == Pick::Tool) {
            toggle(tools, ref);
            updateTools();
            startPick(target);
        } else if (joinBox->isChecked()) {
            toggle(p.sources, ref);
            p.source = p.sources.value(0);
            refresh();
            startPick(target);
        } else {
            p.source = ref;
            p.sources.clear();
            refresh();
        }
    });
    QObject::connect(joinBox, &QCheckBox::toggled, &dialog, [&](bool enabled) {
        if (enabled && p.sources.isEmpty() && p.source.kind >= 0) p.sources.append(p.source);
        if (!enabled) p.sources.clear();
        refresh();
    });
    QObject::connect(removeSource, &QPushButton::clicked, &dialog, [&] {
        const int row = sourceList->currentRow();
        if (row < 0 || row >= p.sources.size()) return;
        p.sources.removeAt(row);
        p.source = p.sources.value(0);
        refresh();
    });
    QObject::connect(removeTool, &QPushButton::clicked, &dialog, [&] {
        const int row = toolList->currentRow();
        if (row < 0 || row >= tools.size()) return;
        tools.removeAt(row);
        updateTools();
    });
    QObject::connect(sourceButton, &QPushButton::clicked, &dialog, [&] {
        if (picking == Pick::Source) stopPick();
        else startPick(Pick::Source);
    });
    QObject::connect(toolButton, &QPushButton::clicked, &dialog, [&] {
        if (picking == Pick::Tool) stopPick();
        else startPick(Pick::Tool);
    });
    QObject::connect(trimBox, &QCheckBox::toggled, &dialog, [&](bool value) {
        p.trimmed = value;
        if (!value && picking == Pick::Tool) stopPick();
        refresh();
    });
    QObject::connect(modeBox, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        p.projected = index == 1;
        if (p.projected) p.view = viewport->curveTrimView();
        refresh();
    });
    QObject::connect(viewButton, &QPushButton::clicked, &dialog, [&] {
        p.view = viewport->curveTrimView();
        refresh();
    });
    QObject::connect(sideBox, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        p.keepStart = index == 0;
        refresh();
    });
    QObject::connect(cutBox, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        if (index < 0) return;
        const double value = cutBox->itemData(index).toDouble();
        if (p.additionalTools.isEmpty()) p.cutHint = value;
        else p.retainedHint = value;
        refresh();
    });
    if (p.source.kind < 0) QTimer::singleShot(0, &dialog, [&] { startPick(Pick::Source); });
    refresh();
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        if (p.source.kind < 0) return QStringLiteral("Scegli il bordo o la curva sorgente.");
        if (p.trimmed && tools.isEmpty()) return QStringLiteral("Scegli almeno una linea di taglio.");
        if (!trimError.isEmpty()) return trimError;
        return apply(definition);
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    viewport->setCurveTrimPreview({}, {});
    scope.reset();
    return accepted;
}

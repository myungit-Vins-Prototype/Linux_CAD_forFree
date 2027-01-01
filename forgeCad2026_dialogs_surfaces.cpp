#include "forgeCad2026_dialogs.h"
#include "cad_drawing_browser.h"
#include "cad_drawing_window.h"
#include "cad_toolbar.h"
#include "cad_curve_extract.h"
#include "cad_loft_correspondence_editor.h"
#include "cad_loft_diagnostics.h"
#include "cad_loft_correspondence.h"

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



bool sweepDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                        const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<SketchObject> &sketches = viewport->sketches();
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    const int limit = replaced >= 0 ? replaced : int(bodies.size());
    QVector<int> curves;
    for (int index = 0; index < limit; ++index)
        if (ForgeCad::isCurveBody(bodies.at(index)) && bodies.at(index).curve) curves.append(index);
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sweep"), {QStringLiteral("sweepDialog")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setObjectName(QStringLiteral("sweepDialog"));
    auto *form = dialog.createScrollableForm();
    form->addRow(new FeatureOperationDiagram(FeatureOperationDiagram::Sweep, &dialog));
    GeometryRef profileRef = initial.sweepProfileRef, pathRef = initial.sweepPathRef;
    auto *profileSource = new QComboBox(&dialog);
    profileSource->setObjectName(QStringLiteral("sweepProfileSource"));
    profileSource->addItems({QStringLiteral("Schizzo"), QStringLiteral("Dalla vista (bordo o curva estratta / 3D)")});
    profileSource->setCurrentIndex(replaced < 0 || profileRef.kind >= 0 || sketches.isEmpty() ? 1 : 0);
    auto *pickProfile = new QPushButton(QStringLiteral("Seleziona sezione nella vista"), &dialog);
    pickProfile->setObjectName(QStringLiteral("sweepPickProfile"));
    configurePickStep(pickProfile);
    auto *profileStatus = new FunctionMessage(&dialog); auto *profileBox = new QComboBox(&dialog), *pathTypeBox = new QComboBox(&dialog), *pathSketchBox = new QComboBox(&dialog),
         *pathChainBox = new QComboBox(&dialog), *curveBox = new QComboBox(&dialog);
    for (const SketchObject &sketch : sketches) {
        profileBox->addItem(sketch.name);
        pathSketchBox->addItem(sketch.name);
    }
    for (int index : curves) curveBox->addItem(bodies.at(index).name);
    pathTypeBox->addItems({QStringLiteral("Schizzo (catena o contorno chiuso di entita' tangenti)"), QStringLiteral("Curva 3D (elica, estratta o schizzo 3D)"), QStringLiteral("Dalla vista (bordo di faccia o curva 3D)")});
    profileBox->setCurrentIndex(sketches.isEmpty() ? -1 : qBound(0, initial.sketchIndex, int(sketches.size()) - 1));
    int pathSketch = initial.pathSketch;
    if (pathSketch < 0 || pathSketch >= sketches.size()) pathSketch = profileBox->currentIndex() == 0 && sketches.size() > 1 ? 1 : 0;
    pathSketchBox->setCurrentIndex(pathSketch);
    pathTypeBox->setCurrentIndex(initial.sweepPath == 1 && !curves.isEmpty() ? 1 : (initial.sweepPath == 0 && sketches.size() > 1 ? 0 : (curves.isEmpty() ? 0 : 1)));
    if (replaced < 0 || pathRef.kind >= 0) pathTypeBox->setCurrentIndex(2);
    pathTypeBox->setObjectName(QStringLiteral("sweepPathSource"));
    curveBox->setCurrentIndex(qMax(0, int(curves.indexOf(initial.firstBody))));
    auto *modeBox = new QComboBox(&dialog);
    modeBox->addItems({QStringLiteral("Torsione minima (segue il percorso senza ruotare attorno)"),
                       QStringLiteral("Frenet (segue la curvatura: molle, filetti)"), QStringLiteral("Orientamento costante (il profilo trasla)")});
    modeBox->setCurrentIndex(qBound(0, initial.sweepMode, 2));
    auto *operationBox = new QComboBox(&dialog);
    operationBox->addItems({QStringLiteral("Corpo nuovo"), QStringLiteral("Unisci ai solidi"), QStringLiteral("Sottrai dai solidi")});
    operationBox->setCurrentIndex(qBound(0, initial.mergeOperation, 2));
    auto *surfaceBox = new QCheckBox(QStringLiteral("Solo superficie (senza coperchi)"), &dialog);
    surfaceBox->setChecked(initial.sweepSurface);
    surfaceBox->setToolTip(QStringLiteral("Una lamina: un profilo chiuso diventa un tubo aperto alle estremita', un profilo aperto una superficie; "
                                          "non si fonde con i solidi"));
    auto *autoBox = new QCheckBox(QStringLiteral("Automatico: i solidi che hanno punti in comune con la sweep"), &dialog);
    autoBox->setChecked(initial.mergeAuto);
    auto *bodyList = new QListWidget(&dialog);
    bodyList->setMinimumHeight(110);
    BodyPicker picker(dialog, viewport, replaced, fillMergeBodyList(bodyList, viewport, replaced, initial.mergeBodies), nullptr, bodyList);
    QWidget *bodyRow = picker.row(bodyList);
    auto *help = new QLabel(QStringLiteral("Il profilo resta dove e' disegnato e si muove con il percorso, che parte dal punto piu' vicino al profilo "
                                           "(di solito lo si disegna sul piano normale al percorso, all'inizio). I tratti del percorso devono essere tangenti."),
                            &dialog);
    help->setWordWrap(true);
    help->setMaximumWidth(360);
    setFunctionMessageRole(help, FunctionMessageRole::Hint);
    auto *pickPath = new QPushButton(QStringLiteral("Seleziona percorso nella vista"), &dialog);
    auto *pathStatus = new FunctionMessage(&dialog); auto *pickStatus = new FunctionMessage(QStringLiteral("Puoi scegliere una singola catena cliccando una sua entità nella scena."), &dialog);
    setFunctionMessageRole(pickStatus, FunctionMessageRole::Hint);
    pickPath->setObjectName(QStringLiteral("sweepPickPath"));
    configurePickStep(pickPath);
    form->addRow(QStringLiteral("Sezione:"), profileSource);
    form->addRow(QStringLiteral("Schizzo della sezione:"), profileBox);
    form->addRow(QString(), pickProfile);
    form->addRow(QString(), profileStatus);
    form->addRow(QStringLiteral("Percorso:"), pathTypeBox);
    form->addRow(QStringLiteral("Schizzo del percorso:"), pathSketchBox);
    form->addRow(QStringLiteral("Catena nello schizzo:"), pathChainBox);
    form->addRow(QString(), pickPath);
    form->addRow(QString(), pathStatus);
    form->addRow(QString(), pickStatus);
    form->addRow(QStringLiteral("Curva del percorso:"), curveBox);
    form->addRow(QStringLiteral("Orientamento:"), modeBox);
    form->addRow(QString(), surfaceBox);
    form->addRow(QStringLiteral("Risultato:"), operationBox);
    form->addRow(QString(), autoBox);
    form->addRow(QStringLiteral("Solidi:"), bodyRow);
    form->addRow(help);
    const PreviewScope scope(viewport, dialog, form, replaced);
    QVector<SketchPathRef> pathComponents;
    const auto refillPaths = [&] {
        const int sketchIndex = pathSketchBox->currentIndex();
        pathComponents = sketchIndex >= 0 && sketchIndex < sketches.size() ? ForgeCad::sketchPathComponents(sketches.at(sketchIndex))
                                                                          : QVector<SketchPathRef>();
        for (SketchPathRef &path : pathComponents) path.sketch = sketchIndex;
        pathChainBox->clear();
        for (int k = 0; k < pathComponents.size(); ++k) {
            const SketchPathRef &path = pathComponents.at(k);
            pathChainBox->addItem(QStringLiteral("Percorso %1 — %2 entità").arg(k + 1).arg(path.segments.size() + path.curves.size()));
        }
        SketchPathRef wanted{initial.pathSketch, initial.pathSegments, initial.pathCurves};
        const int selected = pathComponents.indexOf(wanted);
        if (selected >= 0 || (replaced >= 0 && sketchIndex == initial.pathSketch && !wanted.empty()))
            pathChainBox->setCurrentIndex(selected);
    };
    refillPaths();
    const auto current = [&] {
        ExtrusionObject d = initial;
        d.operation = -1;
        d.feature = BodyFeature::Sweep;
        d.sweepProfileRef = profileSource->currentIndex() == 1 ? profileRef : GeometryRef{};
        d.sweepPathRef = pathTypeBox->currentIndex() == 2 ? pathRef : GeometryRef{};
        d.sketchIndex = profileSource->currentIndex() == 0 ? profileBox->currentIndex() : -1;
        d.plane = sketches.value(d.sketchIndex).plane;
        d.sweepPath = pathTypeBox->currentIndex() == 1 ? 1 : 0;
        d.pathSketch = pathSketchBox->currentIndex();
        d.pathSegments.clear(); d.pathCurves.clear();
        if (pathTypeBox->currentIndex() == 0) {
            const int chain = pathChainBox->currentIndex();
            if (chain >= 0 && chain < pathComponents.size()) {
                d.pathSegments = pathComponents.at(chain).segments;
                d.pathCurves = pathComponents.at(chain).curves;
            } else {
                d.pathSegments = {-1};
            }
        }
        d.firstBody = d.sweepPathRef.kind >= 0 && ForgeCad::isBodyRef(d.sweepPathRef) ? d.sweepPathRef.index
            : d.sweepPath == 1 && !curves.isEmpty() ? curves.at(qMax(0, curveBox->currentIndex())) : -1;
        d.sweepMode = modeBox->currentIndex();
        d.sweepSurface = surfaceBox->isChecked();
        d.mergeOperation = d.sweepSurface ? 0 : operationBox->currentIndex();
        d.mergeAuto = autoBox->isChecked();
        d.mergeBodies.clear();
        for (int row = 0; row < bodyList->count() && !d.sweepSurface; ++row)
            if (bodyList->item(row)->checkState() == Qt::Checked)
                d.mergeBodies.append(bodyList->item(row)->data(Qt::UserRole).toInt());
        return d;
    };
    const auto validationError = [&](const ExtrusionObject &d) -> QString {
        if (d.sweepProfileRef.kind < 0 && d.sketchIndex < 0) return QStringLiteral("Seleziona la sezione nella vista o scegli uno schizzo.");
        if (pathTypeBox->currentIndex() == 2 && d.sweepPathRef.kind < 0) return QStringLiteral("Seleziona il percorso nella vista.");
        if (d.sweepPathRef.kind < 0 && d.sweepPath == 1 && d.firstBody < 0) return QStringLiteral("Nella scena non ci sono curve 3D da usare come percorso.");
        if (d.sweepPathRef.kind < 0 && d.sweepPath == 0 && pathChainBox->currentIndex() < 0)
            return QStringLiteral("Seleziona una catena valida nello schizzo del percorso.");
        if (d.sweepPathRef.kind < 0 && d.sweepProfileRef.kind < 0 && d.sweepPath == 0 && d.pathSketch == d.sketchIndex) return QStringLiteral("Profilo e percorso devono stare in schizzi diversi.");
        if (d.mergeOperation != 0 && !d.mergeAuto && d.mergeBodies.isEmpty())
            return QStringLiteral("Spunta almeno un solido (o scegli Automatico).");
        return {};
    };
    const auto refresh = [&] {
        profileBox->setEnabled(profileSource->currentIndex() == 0 && !sketches.isEmpty());
        profileStatus->setText(profileSource->currentIndex() == 1
            ? profileRef.kind >= 0 ? ForgeCad::geometryRefText(profileRef, sketches, bodies) : QStringLiteral("Scegli una sezione piana nella vista.")
            : sketches.value(profileBox->currentIndex()).name);
        form->setRowVisible(profileBox, profileSource->currentIndex() == 0);
        form->setRowVisible(pathSketchBox, pathTypeBox->currentIndex() == 0);
        form->setRowVisible(pathChainBox, pathTypeBox->currentIndex() == 0);
        form->setRowVisible(curveBox, pathTypeBox->currentIndex() == 1);
        pathSketchBox->setEnabled(pathTypeBox->currentIndex() == 0);
        pathChainBox->setEnabled(pathTypeBox->currentIndex() == 0);
        pickPath->setEnabled(true);
        curveBox->setEnabled(pathTypeBox->currentIndex() == 1 && !curves.isEmpty());
        pathStatus->setText(pathTypeBox->currentIndex() == 2
            ? pathRef.kind >= 0 ? ForgeCad::geometryRefText(pathRef, sketches, bodies) : QStringLiteral("Scegli il percorso nella vista.")
            : pathTypeBox->currentIndex() == 1 ? curveBox->currentText() : pathSketchBox->currentText() + QStringLiteral(" / ") + pathChainBox->currentText());
        QVector<GeometryRef> marks;
        const auto definition = current();
        if (definition.sweepProfileRef.kind >= 0) marks.append(definition.sweepProfileRef);
        if (definition.sweepPathRef.kind >= 0) marks.append(definition.sweepPathRef);
        viewport->setReferenceMarks(marks);
        // La superficie non si fonde con i solidi.
        operationBox->setEnabled(!surfaceBox->isChecked());
        const bool merge = !surfaceBox->isChecked() && operationBox->currentIndex() != 0;
        form->setRowVisible(autoBox, merge);
        form->setRowVisible(bodyRow, merge);
        bodyRow->setEnabled(!autoBox->isChecked());
        if (!merge || autoBox->isChecked()) picker.stop();
        if (validationError(definition).isEmpty()) {
            scope.request(viewport->withMergeCandidates(definition, limit));
        } else {
            viewport->clearPreview();
            scope.label->setText(QStringLiteral("in attesa dei riferimenti"));
        }
    };
    QObject::connect(pathSketchBox, &QComboBox::currentIndexChanged, &dialog, [&](int) { refillPaths(); refresh(); });
    for (QComboBox *box : {profileSource, profileBox, pathTypeBox, pathChainBox, curveBox, modeBox, operationBox})
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(autoBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(surfaceBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(bodyList, &QListWidget::itemChanged, &dialog, [&] {
        if (!picker.handling()) refresh();
    });
    picker.changed = refresh;
    picker.message = [&](const QString &text, bool) { scope.label->setText(text); };
    int graphicalTarget = 0;  // 1 sezione, 2 percorso
    const auto armPick = [&](int target) {
        picker.stop();
        viewport->cancelReferencePick();
        graphicalTarget = target;
        pickProfile->setChecked(target == 1); pickPath->setChecked(target == 2);
        const QString reason = viewport->beginReferencePick(ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine, replaced);
        if (!reason.isEmpty()) { graphicalTarget = 0; pickProfile->setChecked(false); pickPath->setChecked(false); }
        pickStatus->setText(reason.isEmpty() ? target == 1
            ? QStringLiteral("1. Clicca la sezione: schizzo, bordo o curva piana. Poi scegli il percorso.")
            : QStringLiteral("2. Clicca il percorso: bordo di faccia, curva estratta, curva o entità di schizzo 3D.") : reason);
    };
    picker.starting = [&] { graphicalTarget = 0; pickProfile->setChecked(false); pickPath->setChecked(false); };
    QObject::connect(pickProfile, &QPushButton::clicked, &dialog, [&] { armPick(1); });
    QObject::connect(pickPath, &QPushButton::clicked, &dialog, [&] { armPick(2); });
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        if (picker.handle(picked, ref)) return;
        if (!picked) {
            graphicalTarget = 0; pickProfile->setChecked(false); pickPath->setChecked(false);
            return;
        }
        if (!graphicalTarget) return;
        std::vector<ForgeCad::Kernel::PathSegment> pieces; QString reason;
        if (!ForgeCad::geometryRefPath(ref, limit, sketches, bodies, pieces, &reason)) {
            pickStatus->setText(reason);
            viewport->beginReferencePick(ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine, replaced);
            return;
        }
        if (graphicalTarget == 1) {
            if (ref.kind == 7) {
                profileRef = {};
                profileBox->setCurrentIndex(ref.index); profileSource->setCurrentIndex(0);
            } else {
                profileRef = ref; profileSource->setCurrentIndex(1);
            }
            refresh(); armPick(2);
        } else {
            if (ref.kind == 7) {
                pathRef = {}; pathTypeBox->setCurrentIndex(0); pathSketchBox->setCurrentIndex(ref.index);
                for (int k = 0; k < pathComponents.size(); ++k)
                    if ((ref.element.kind == 0 ? pathComponents.at(k).segments : pathComponents.at(k).curves).contains(ref.element.element)) {
                        pathChainBox->setCurrentIndex(k); break;
                    }
            } else { pathRef = ref; pathTypeBox->setCurrentIndex(2); }
            graphicalTarget = 0; pickProfile->setChecked(false); pickPath->setChecked(false);
            pickStatus->setText(QStringLiteral("Sezione e percorso selezionati. Regola l'orientamento e verifica l'anteprima."));
            refresh();
        }
    });
    QObject::connect(&dialog, &QDialog::finished, viewport, [viewport] {
        viewport->cancelReferencePick(); viewport->setReferencePickCallback({}); viewport->setReferenceMarks({});
    });
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    refresh();
    if (replaced < 0) armPick(1);
    const auto commit = [&] {
        const ExtrusionObject d = current();
        const QString error = validationError(d);
        return error.isEmpty() ? apply(d) : error;
    };
    return runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, commit);
}

bool loftDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                       const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<SketchObject> &sketches = viewport->sketches();
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("loft"), {QStringLiteral("loftDialog")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setObjectName(QStringLiteral("loftDialog"));
    dialog.setWindowTitle(title);
    dialog.setMinimumSize(350, 300);
    dialog.setProperty("functionPanelPreferredWidth",380);
    dialog.setSizeGripEnabled(false);
    dialog.setWindowFlag(Qt::MSWindowsFixedSizeDialogHint, false);
    auto *form = dialog.createScrollableForm();
    auto *dialogLayout = static_cast<QVBoxLayout *>(dialog.layout());
    auto *scroll = dialog.findChild<QScrollArea *>(QStringLiteral("functionDialogScroll"));
    auto *list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("loftSections"));
    QVector<GeometryRef> sectionRefs = initial.loftSections;
    QVector<GeometryRef> edgeGuides = initial.loftEdgeGuides;
    connectReferenceList(list, dialog, viewport, [&](QListWidgetItem *item) {
        const int pos = item->data(Qt::UserRole + 1).toInt();
        return pos >= 0 && pos < sectionRefs.size() ? QVector<GeometryRef>{sectionRefs.at(pos)} : QVector<GeometryRef>();
    });
    const auto sameRef = [](const GeometryRef &a,const GeometryRef &b) {
        if(a.kind!=b.kind || a.index!=b.index || a.element!=b.element || a.sketchChain!=b.sketchChain) return false;
        if(a.kind!=4 && a.kind!=9 && a.kind!=5) return true;
        if(a.kind==5 && !a.point.name.isEmpty() && !b.point.name.isEmpty()) return a.point.name==b.point.name;
        if(a.point.subshape>=0 || b.point.subshape>=0) return a.point.subshape==b.point.subshape;
        return std::hypot(a.point.x-b.point.x,std::hypot(a.point.y-b.point.y,a.point.z-b.point.z))<1e-9;
    };
    const auto sectionText = [&](const GeometryRef &ref) {
        if(ref.kind==7 && ref.element.kind==-1) return sketches.value(ref.index).name;
        return ForgeCad::geometryRefText(ref,sketches,viewport->extrusions());
    };
    const auto appendSection = [&](const GeometryRef &ref) {
        int pos=-1;
        for(int k=0;k<sectionRefs.size();++k) if(sameRef(sectionRefs.at(k),ref)) {pos=k;break;}
        if(pos<0) {pos=sectionRefs.size();sectionRefs.append(ref);}
        auto *item=new QListWidgetItem(sectionText(ref),list);
        item->setData(Qt::UserRole,ref.kind==7 && ref.element.kind==-1?ref.index:-1);
        item->setData(Qt::UserRole+1,pos);
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        return item;
    };
    for (const auto &ref : initial.loftSections) appendSection(ref);
    if (initial.loftSections.isEmpty()) {
        for (int index : initial.loftSketches) {
            GeometryRef ref; ref.kind = 7; ref.index = index;
            appendSection(ref);
        }
    }
    auto *removeSection=new QPushButton(QStringLiteral("Rimuovi sezione"),&dialog);
    removeSection->setObjectName(QStringLiteral("loftRemoveSection"));
    auto *moveRow = new QWidget(&dialog);
    auto *moveLayout = new QHBoxLayout(moveRow);
    moveLayout->setContentsMargins(0, 0, 0, 0);
    auto *up = new QPushButton(QStringLiteral("↑"), moveRow), *down = new QPushButton(QStringLiteral("↓"), moveRow);
    auto *pickSections = new QPushButton(QStringLiteral("Scegli sezioni nella vista"), moveRow);
    moveLayout->addWidget(pickSections);
    moveLayout->addWidget(removeSection);
    pickSections->setObjectName(QStringLiteral("loftPickSections"));
    moveLayout->addStretch(1);
    auto *ruledBox = new QCheckBox(QStringLiteral("Rigato (superfici rigate tra sezioni consecutive)"), &dialog);
    ruledBox->setChecked(initial.loftRuled);
    auto *mergeFacesBox = new QCheckBox(QStringLiteral("Unisci facce tangenti"), &dialog);
    mergeFacesBox->setObjectName(QStringLiteral("loftMergeTangentFaces"));
    mergeFacesBox->setChecked(initial.loftMergeTangentFaces);
    mergeFacesBox->setToolTip(QStringLiteral("Unisce le pezze NURBS compatibili e tangenti senza modificare la forma. Conserva gli spigoli reali e i bordi non compatibili."));
    auto *surfaceBox = new QCheckBox(QStringLiteral("Solo superficie (senza coperchi)"), &dialog);
    surfaceBox->setChecked(initial.loftSurface);
    surfaceBox->setToolTip(QStringLiteral("Una lamina: con sezioni chiuse il tubo che passa per le sezioni, aperto alle estremita'"));
    auto *guides = new QListWidget(&dialog);
    guides->setObjectName(QStringLiteral("loftGuides"));
    for (auto *items : {list, guides}) {
        items->setMinimumHeight(qMax(120, 5 * items->fontMetrics().lineSpacing()));
        items->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    }
    QVector<SketchPathRef> partialSelections = initial.loftGuidePaths;
    connectReferenceList(guides, dialog, viewport, [&](QListWidgetItem *item) {
        const int kind = item->data(Qt::UserRole).toInt(), index = item->data(Qt::UserRole + 1).toInt();
        if (kind == 2 && index >= 0 && index < edgeGuides.size()) return QVector<GeometryRef>{edgeGuides.at(index)};
        QVector<GeometryRef> refs;
        if (kind == 0 && index >= 0 && index < sketches.size()) {
            GeometryRef ref; ref.kind = 7; ref.index = index; ref.element = {-1, -1, -1}; refs.append(ref);
        }
        if (kind == 1 && index >= 0 && index < partialSelections.size()) {
            const auto &path = partialSelections.at(index);
            for (int segment : path.segments) { GeometryRef ref; ref.kind = 7; ref.index = path.sketch; ref.element = {0, segment, -1}; refs.append(ref); }
            for (int curve : path.curves) { GeometryRef ref; ref.kind = 7; ref.index = path.sketch; ref.element = {1, curve, -1}; refs.append(ref); }
        }
        return refs;
    });
    QVector<LoftGuideCrossCondition> crossConditions;
    const auto appendGuide = [&](int kind, int index) {
        const QSignalBlocker block(guides);
        QString text;
        if (kind == 0) text = sketches.value(index).name;
        else if (kind == 1) {
            const auto &path = partialSelections.at(index);
            text = QStringLiteral("%1 — selezione parziale (%2 entità)")
                .arg(sketches.value(path.sketch).name).arg(path.segments.size() + path.curves.size());
        } else text = ForgeCad::geometryRefText(edgeGuides.at(index), sketches, viewport->extrusions());
        auto *item = new QListWidgetItem(text, guides);
        item->setData(Qt::UserRole, kind);
        item->setData(Qt::UserRole + 1, index);
        item->setData(Qt::UserRole + 3, initial.loftGuideContinuity);
        item->setData(Qt::UserRole + 4, initial.loftGuideInfluence);
        item->setData(Qt::UserRole + 5, text);
        item->setData(Qt::UserRole + 6, crossConditions.size());
        crossConditions.append(LoftGuideCrossCondition{});
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        item->setText(QStringLiteral("%1 — G%2 / %3 %").arg(text).arg(initial.loftGuideContinuity)
                      .arg(100 * initial.loftGuideInfluence, 0, 'g', 3));
        return item;
    };
    const auto guideLabel = [&](QListWidgetItem *item) {
        const QSignalBlocker blocker(guides);
        const auto &cross = crossConditions.at(item->data(Qt::UserRole + 6).toInt());
        const QString suffix = cross.mode == 1 ? (cross.reverse ? QStringLiteral(" / normale invertita") : QStringLiteral(" / normale"))
            : cross.mode == 2 ? QStringLiteral(" / tangente alle facce") : QString();
        item->setText(QStringLiteral("%1 — G%2 / %3 %%4").arg(item->data(Qt::UserRole + 5).toString())
                      .arg(item->data(Qt::UserRole + 3).toInt()).arg(100 * item->data(Qt::UserRole + 4).toDouble(), 0, 'g', 3).arg(suffix));
    };
    for (int index : ForgeCad::loftGuideSequence(initial)) {
        QListWidgetItem *item;
        if (index < initial.loftGuides.size()) item = appendGuide(0, initial.loftGuides.at(index));
        else if (index < initial.loftGuides.size() + partialSelections.size())
            item = appendGuide(1, index - initial.loftGuides.size());
        else item = appendGuide(2, index - initial.loftGuides.size() - partialSelections.size());
        item->setData(Qt::UserRole + 3, initial.loftGuideContinuities.value(index, initial.loftGuideContinuity));
        item->setData(Qt::UserRole + 4, initial.loftGuideInfluences.value(index, initial.loftGuideInfluence));
        crossConditions[item->data(Qt::UserRole + 6).toInt()] = initial.loftGuideCrossConditions.value(index);
        guideLabel(item);
    }
    auto *guideButtons = new QWidget(&dialog);
    auto *guideButtonsLayout = new QHBoxLayout(guideButtons);
    guideButtonsLayout->setContentsMargins(0,0,0,0);
    auto *guideUp = new QPushButton(QStringLiteral("↑"), guideButtons);
    auto *guideDown = new QPushButton(QStringLiteral("↓"), guideButtons);
    auto *removeGuide = new QPushButton(QStringLiteral("Rimuovi guida"), guideButtons);
    guideUp->setObjectName(QStringLiteral("loftGuideUp"));
    guideDown->setObjectName(QStringLiteral("loftGuideDown"));
    removeGuide->setObjectName(QStringLiteral("loftRemoveGuide"));
    guideButtonsLayout->addWidget(removeGuide); guideButtonsLayout->addStretch(1);
    auto *pickGuides = new QPushButton(QStringLiteral("Scegli guide nella vista"), &dialog);
    pickGuides->setObjectName(QStringLiteral("loftPickGuides"));
    auto *pickChain = new QPushButton(QStringLiteral("Scegli tratti della guida"), &dialog);
    pickChain->setObjectName(QStringLiteral("loftPickGuideChain"));
    pickChain->setCheckable(true);
    auto *addChain = new QPushButton(QStringLiteral("Aggiungi guida"), &dialog);
    addChain->setObjectName(QStringLiteral("loftAddGuideChain"));
    addChain->setEnabled(false);
    auto *pickStatus = new FunctionMessage(QStringLiteral("Scegli sezioni e guide nella vista o nella storyboard. Un secondo clic le rimuove."), &dialog);
    const auto influence = [&](double value) {
        auto *spin = new ForgeCad::ExpressionSpinBox(&dialog);
        spin->setLengthMeasurement(false);
        spin->setRange(0.0, 100.0);
        spin->setSuffix(QStringLiteral(" %"));
        spin->setDecimals(0);
        spin->setValue(100.0 * value);
        return spin;
    };
    QDoubleSpinBox *guideInfluence = influence(initial.loftGuideInfluence);
    guideInfluence->setObjectName(QStringLiteral("loftGuideInfluence"));
    auto *guideContinuity = new QComboBox(&dialog);
    guideContinuity->setObjectName(QStringLiteral("loftGuideContinuity"));
    guideContinuity->addItems({QStringLiteral("G0 — solo attraversamento"), QStringLiteral("G1 — segue la tangente (consigliato)"),
                               QStringLiteral("G2 — segue tangente e curvatura")});
    guideContinuity->setCurrentIndex(qBound(0, initial.loftGuideContinuity, 2));
    auto *crossMode = new QComboBox(&dialog);
    crossMode->setObjectName(QStringLiteral("loftGuideCrossMode"));
    crossMode->addItems({QStringLiteral("Libero"), QStringLiteral("G1 — normale al piano del profilo"),
                        QStringLiteral("G1 — tangente alle facce adiacenti")});
    auto *crossReverse = new QPushButton(QStringLiteral("Inverti normale"), &dialog);
    crossReverse->setObjectName(QStringLiteral("loftGuideCrossReverse")); crossReverse->setCheckable(true);
    auto *crossRow = new QWidget(&dialog); auto *crossLayout = new QHBoxLayout(crossRow);
    crossLayout->setContentsMargins(0,0,0,0); crossLayout->addWidget(crossMode,1); crossLayout->addWidget(crossReverse);
    auto *crossReferences = wrappedNote(QString(), &dialog);
    crossReferences->setObjectName(QStringLiteral("loftGuideCrossReferences"));
    auto *crossPick = new QPushButton(QStringLiteral("Scegli appoggio nella vista"), &dialog);
    crossPick->setObjectName(QStringLiteral("loftGuideCrossPick")); crossPick->setCheckable(true);
    auto *crossClear = new QPushButton(QStringLiteral("Azzera appoggi"), &dialog);
    crossClear->setObjectName(QStringLiteral("loftGuideCrossClear"));
    auto *crossButtons = new QWidget(&dialog); auto *crossButtonsLayout = new QHBoxLayout(crossButtons);
    crossButtonsLayout->setContentsMargins(0,0,0,0); crossButtonsLayout->addWidget(crossPick); crossButtonsLayout->addWidget(crossClear);
    auto *help = new QLabel(QStringLiteral("Le sezioni vanno ordinate. Ogni guida deve essere una catena aperta e attraversare una sola volta ogni sezione; "
                                           "non può essere usata anche come sezione. Seleziona una guida nell'elenco per regolarne continuita' e influenza. Per le guide, G1 segue la tangente senza trasferire la curvatura che può creare flessi; G2 la trasferisce. "
                                           "La condizione trasversale regola l'uscita dalla guida: normale al piano dello schizzo, "
                                           "oppure tangente alle facce scelte. Per una curva 3D scegli un piano esplicito. "
                                           "Le sezioni devono essere compatibili con la condizione scelta."),
                            &dialog);
    help->setWordWrap(true);
    help->setMaximumWidth(570);
    // Etichette e frecce locali: le altre righe lunghe non rubano spazio agli elenchi.
    const auto addList = [&](const QString &label, QListWidget *items, QPushButton *upButton, QPushButton *downButton) {
        auto *row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row); layout->setContentsMargins(0,0,0,0); layout->setSpacing(6);
        layout->addWidget(new QLabel(label, row),0,Qt::AlignTop);
        layout->addWidget(items,1);
        auto *arrows = new QVBoxLayout; arrows->setSpacing(4);
        upButton->setFixedWidth(28); downButton->setFixedWidth(28);
        upButton->setToolTip(QStringLiteral("Sposta verso l'alto")); downButton->setToolTip(QStringLiteral("Sposta verso il basso"));
        upButton->setAccessibleName(label + QStringLiteral(" sposta verso l'alto"));
        downButton->setAccessibleName(label + QStringLiteral(" sposta verso il basso"));
        arrows->addWidget(upButton); arrows->addWidget(downButton); arrows->addStretch(); layout->addLayout(arrows);
        form->addRow(row);
    };
    up->setObjectName(QStringLiteral("loftSectionUp")); down->setObjectName(QStringLiteral("loftSectionDown"));
    form->addRow(new LoftSelectionDiagram(&dialog));
    auto *sectionScope = new QComboBox(&dialog);
    sectionScope->setObjectName(QStringLiteral("loftSectionScope"));
    sectionScope->addItems({QStringLiteral("Schizzo intero"), QStringLiteral("Singolo tratto"), QStringLiteral("Tratti consecutivi")});
    sectionScope->setToolTip(QStringLiteral("Vale per i prossimi clic in vista. Nella storyboard puoi scegliere direttamente lo schizzo o un suo tratto."));
    form->addRow(QStringLiteral("Sezioni in vista:"), sectionScope);
    auto *sectionChainRow = new QWidget(&dialog);
    auto *sectionChainLayout = new QHBoxLayout(sectionChainRow);
    sectionChainLayout->setContentsMargins(0, 0, 0, 0);
    auto *addSectionChain = new QPushButton(QStringLiteral("Aggiungi sezione"), sectionChainRow);
    addSectionChain->setObjectName(QStringLiteral("loftAddSectionChain"));
    auto *resetSectionChain = new QPushButton(QStringLiteral("Azzera tratti"), sectionChainRow);
    resetSectionChain->setObjectName(QStringLiteral("loftResetSectionChain"));
    sectionChainLayout->addWidget(addSectionChain);
    sectionChainLayout->addWidget(resetSectionChain);
    sectionChainLayout->addStretch();
    auto *chainStatus = new QLabel(&dialog);
    chainStatus->setObjectName(QStringLiteral("loftSectionChainStatus"));
    chainStatus->setWordWrap(true);
    form->addRow(chainStatus);
    form->addRow(sectionChainRow);
    form->setRowVisible(chainStatus, false);
    form->setRowVisible(sectionChainRow, false);
    addList(QStringLiteral("Sezioni:"),list,up,down);
    form->addRow(moveRow);
    auto *correspondences = new ForgeCad::LoftCorrespondenceEditor(viewport,replaced,&dialog);
    const auto sectionKeys = [&] {
        QVector<int> keys;
        for (int i=0;i<list->count();++i)
            keys.append(list->item(i)->data(Qt::UserRole+1).toInt());
        return keys;
    };
    correspondences->initialize(sectionKeys(),initial.loftCorrespondences);
    addList(QStringLiteral("Guide:"),guides,guideUp,guideDown);
    guideButtonsLayout->insertWidget(0,pickGuides);
    form->addRow(guideButtons);
    auto *chainButtons = new QHBoxLayout;
    chainButtons->addWidget(pickChain);
    chainButtons->addWidget(addChain);
    chainButtons->addStretch();
    form->addRow(chainButtons);
    form->addRow(pickStatus);
    form->addRow(correspondences);
    form->addRow(QStringLiteral("Continuita' guida selezionata:"), guideContinuity);
    form->addRow(QStringLiteral("Influenza guida selezionata:"), guideInfluence);
    form->addRow(QStringLiteral("Condizione trasversale:"), crossRow);
    form->addRow(QStringLiteral("Appoggi della guida:"), crossReferences);
    form->addRow(QString(), crossButtons);
    ExtrusionObject endpointDefinition = initial;
    SurfaceEndControls endControls(dialog, *form, viewport, replaced, endpointDefinition);
    form->addRow(QString(), ruledBox);
    form->addRow(QString(), mergeFacesBox);
    form->addRow(QString(), surfaceBox);
    form->addRow(help);
    for (int row=0;row<form->rowCount();++row) if (auto *item=form->itemAt(row,QFormLayout::LabelRole))
        if (auto *label=qobject_cast<QLabel *>(item->widget())) {label->setWordWrap(true);label->setMaximumWidth(110);}
    for (auto *combo:dialog.findChildren<QComboBox *>()) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(14);
    }
    auto *footer = new QWidget(&dialog);
    footer->setObjectName(QStringLiteral("loftFooter"));
    auto *footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(0, 0, 0, 0);
    const PreviewScope scope(viewport, dialog, form, replaced, footerLayout);
    // Gli errori della loft nominano guida e sezione: lascia visibili entrambe.
    scope.label->setMinimumHeight(64);
    const auto current = [&] {
        ExtrusionObject d = initial;
        d.operation = -1;
        d.feature = BodyFeature::Loft;
        d.loftSketches.clear();
        d.loftSections.clear();
        for (int key : sectionKeys()) {
            const GeometryRef &ref = sectionRefs.at(key);
            d.loftSections.append(ref);
            if (ref.kind == 7 && ref.element.kind == -1) d.loftSketches.append(ref.index);
        }
        d.loftEdgeGuides.clear(); d.loftGuides.clear(); d.loftGuidePaths.clear(); d.loftGuideOrder.clear();
        QVector<QPair<int,int>> selected;
        QVector<int> modes; QVector<double> influences; QVector<LoftGuideCrossCondition> controls;
        for (int row = 0; row < guides->count(); ++row) {
            const auto *item = guides->item(row);
            modes.append(item->data(Qt::UserRole + 3).toInt());
            influences.append(item->data(Qt::UserRole + 4).toDouble());
            controls.append(crossConditions.at(item->data(Qt::UserRole + 6).toInt()));
            const int kind = item->data(Qt::UserRole).toInt(), index = item->data(Qt::UserRole+1).toInt();
            if (kind == 0) { selected.append({kind,d.loftGuides.size()}); d.loftGuides.append(index); }
            else if (kind == 1) { selected.append({kind,d.loftGuidePaths.size()}); d.loftGuidePaths.append(partialSelections.at(index)); }
            else { selected.append({kind,d.loftEdgeGuides.size()}); d.loftEdgeGuides.append(edgeGuides.at(index)); }
        }
        d.loftGuideContinuities.resize(selected.size()); d.loftGuideInfluences.resize(selected.size());
        d.loftGuideCrossConditions.resize(selected.size());
        for (int i = 0; i < selected.size(); ++i) {
            const auto &entry = selected[i];
            const int index = entry.second + (entry.first > 0 ? d.loftGuides.size() : 0)
                + (entry.first > 1 ? d.loftGuidePaths.size() : 0);
            d.loftGuideOrder.append(index);
            d.loftGuideContinuities[index] = modes[i]; d.loftGuideInfluences[index] = influences[i];
            d.loftGuideCrossConditions[index] = controls[i];
        }
        d.loftRuled = ruledBox->isChecked();
        d.loftMergeTangentFaces = mergeFacesBox->isChecked();
        d.loftSurface = surfaceBox->isChecked();
        endControls.copyTo(d);
        d.loftGuideContinuity = initial.loftGuideContinuity;
        d.loftGuideInfluence = initial.loftGuideInfluence;
        d.sketchIndex = d.loftSketches.value(0, -1);
        d.plane = sketches.value(d.sketchIndex).plane;
        correspondences->copyTo(d,sectionKeys());
        return d;
    };
    const auto refreshGuideNormal = [&](const ExtrusionObject &d) {
        const int row = guides->currentRow();
        if (row < 0) {
            viewport->setLoftGuideNormal({});
            return;
        }
        const int owner = replaced < 0 ? int(viewport->extrusions().size()) : replaced;
        viewport->setLoftGuideNormal(ForgeCad::loftGuideNormalArrow(d, row, owner, sketches, viewport->extrusions()));
    };
    const auto refresh = [&] {
        removeSection->setEnabled(list->currentRow() >= 0);
        removeGuide->setEnabled(guides->currentRow() >= 0);
        ExtrusionObject d = current();
        refreshGuideNormal(d);
        correspondences->synchronize(d,sectionKeys());
        correspondences->copyTo(d,sectionKeys());
        if (d.loftSections.size() >= 2) scope.request(d);
        else {
            viewport->clearPreview();
            scope.label->setText(QStringLiteral("seleziona almeno due sezioni"));
        }
    };
    correspondences->changed = refresh;
    QObject::connect(&dialog, &QDialog::finished, correspondences, [correspondences, viewport] {
        correspondences->stop();
        viewport->setLoftGuideNormal({});
    });
    constexpr int chainTarget = 4, sectionChainTarget = 5;
    int graphicalTarget = 0;  // 1 sezioni, 2 guide, 3 appoggi guida
    SketchPathRef draftChain;
    const auto resetDraft = [&] {
        draftChain = {};
        addChain->setEnabled(false);
        addSectionChain->setEnabled(false);
        resetSectionChain->setEnabled(false);
        chainStatus->setText(QStringLiteral("Scegli almeno due tratti consecutivi dello stesso schizzo."));
        viewport->setReferenceMarks({});
    };
    const auto setGraphicalTarget = [&](int target) {
        if (target != graphicalTarget && (graphicalTarget == chainTarget || graphicalTarget == sectionChainTarget
                                           || target == sectionChainTarget)) resetDraft();
        graphicalTarget = target;
        form->setRowVisible(chainStatus, target == sectionChainTarget);
        form->setRowVisible(sectionChainRow, target == sectionChainTarget);
        pickSections->setChecked(target == 1 || target == sectionChainTarget);
        pickGuides->setChecked(target == 2);
        crossPick->setChecked(target == 3);
        pickChain->setChecked(target == chainTarget);
        if (target == 1) dialog.setActiveStep(list, QStringLiteral("Sezioni"));
        else if (target == sectionChainTarget) dialog.setActiveStep(list, QStringLiteral("Tratti sezione"));
        else if (target == 2) dialog.setActiveStep(guides, QStringLiteral("Guide"));
        else if (target == 3) dialog.setActiveStep(crossPick, QStringLiteral("Appoggi guida"));
        else if (target == chainTarget) dialog.setActiveStep(pickChain, QStringLiteral("Tratti guida"));
        else dialog.setActiveStep(nullptr);
    };
    const auto syncGuideControls = [&] {
        const auto *item = guides->currentItem();
        const QSignalBlocker blockMode(guideContinuity), blockInfluence(guideInfluence), blockCross(crossMode), blockReverse(crossReverse);
        const bool editable = item && !ruledBox->isChecked();
        guideContinuity->setEnabled(editable); guideInfluence->setEnabled(editable); crossMode->setEnabled(editable);
        const auto condition = item ? crossConditions.at(item->data(Qt::UserRole + 6).toInt()) : LoftGuideCrossCondition{};
        crossReverse->setEnabled(editable && condition.mode == 1); crossReverse->setChecked(condition.reverse);
        crossMode->setCurrentIndex(condition.mode); crossPick->setEnabled(editable && condition.mode > 0);
        crossPick->setText(condition.mode == 1 ? QStringLiteral("Scegli piano nella vista") : QStringLiteral("Scegli facce adiacenti"));
        crossClear->setEnabled(editable && !condition.references.isEmpty());
        QStringList names;
        for (const auto &ref : condition.references) {
            QString text=ForgeCad::geometryRefText(ref, sketches, viewport->extrusions());
            if(ref.kind==5 && ref.point.subshape>=0)text=QStringLiteral("F%1 — %2").arg(ref.point.subshape).arg(text);
            names.append(text);
        }
        crossReferences->setText(names.isEmpty() ? (condition.mode == 1 ? QStringLiteral("Piano dello schizzo; per curve 3D scegli un piano")
            : condition.mode == 2 ? QStringLiteral("Scegli le facce adiacenti alla guida") : QStringLiteral("Nessuno")) : names.join(QStringLiteral("\n")));
        crossReferences->setMinimumHeight(qMax(crossReferences->fontMetrics().lineSpacing()*qMax(1,int(names.size())),
            crossReferences->heightForWidth(qMax(120,crossReferences->width()))));
        if (item) {
            guideContinuity->setCurrentIndex(item->data(Qt::UserRole + 3).toInt());
            guideInfluence->setValue(100 * item->data(Qt::UserRole + 4).toDouble());
        }
        if (editable && condition.mode == 1) refreshGuideNormal(current());
        else viewport->setLoftGuideNormal({});
    };
    const auto changeGuideCondition = [&] {
        if (auto *item = guides->currentItem()) {
            { const QSignalBlocker block(guides);
              const auto &cross=crossConditions.at(item->data(Qt::UserRole+6).toInt());
              item->setData(Qt::UserRole + 3, cross.mode ? qMax(1,guideContinuity->currentIndex()) : guideContinuity->currentIndex());
              item->setData(Qt::UserRole + 4, guideInfluence->value() / 100.0); }
            guideLabel(item); syncGuideControls(); refresh();
        }
    };
    QObject::connect(crossMode, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (auto *item = guides->currentItem()) {
            auto &condition = crossConditions[item->data(Qt::UserRole + 6).toInt()];
            condition.mode = crossMode->currentIndex(); condition.references.clear(); condition.reverse = false;
            if(graphicalTarget==3) { viewport->cancelReferencePick(); setGraphicalTarget(0); }
            if (condition.mode && item->data(Qt::UserRole + 3).toInt() == 0) item->setData(Qt::UserRole + 3, 1);
            if (condition.mode && item->data(Qt::UserRole + 4).toDouble() <= 0) item->setData(Qt::UserRole + 4, 1.0);
            guideLabel(item); syncGuideControls(); refresh();
        }
    });
    QObject::connect(crossReverse, &QPushButton::toggled, &dialog, [&](bool reverse) {
        if (auto *item = guides->currentItem()) {
            crossConditions[item->data(Qt::UserRole + 6).toInt()].reverse = reverse;
            guideLabel(item); refresh();
        }
    });
    QObject::connect(crossClear, &QPushButton::clicked, &dialog, [&] {
        if (auto *item = guides->currentItem()) {
            crossConditions[item->data(Qt::UserRole + 6).toInt()].references.clear(); syncGuideControls(); refresh();
        }
    });
    QObject::connect(guides, &QListWidget::currentRowChanged, &dialog, syncGuideControls);
    QObject::connect(guides, &QListWidget::itemChanged, &dialog, syncGuideControls);
    QObject::connect(ruledBox, &QCheckBox::toggled, &dialog, syncGuideControls);
    if (list->count()) list->setCurrentRow(0);
    if (guides->count()) guides->setCurrentRow(0);
    QObject::connect(list, &QListWidget::currentRowChanged, &dialog, [=](int row) { removeSection->setEnabled(row >= 0); });
    QObject::connect(guides, &QListWidget::currentRowChanged, &dialog, [=](int row) { removeGuide->setEnabled(row >= 0); });
    syncGuideControls();
    endControls.changed = refresh;
    const auto move = [&](int step) {
        const int row = list->currentRow();
        if (row < 0 || row + step < 0 || row + step >= list->count()) return;
        QListWidgetItem *item = list->takeItem(row);
        list->insertItem(row + step, item);
        list->setCurrentRow(row + step);
        refresh();
    };
    QObject::connect(up, &QPushButton::clicked, &dialog, [&] { move(-1); });
    QObject::connect(down, &QPushButton::clicked, &dialog, [&] { move(1); });
    const auto moveGuide = [&](int step) {
        const int row = guides->currentRow();
        if (row < 0 || row + step < 0 || row + step >= guides->count()) return;
        auto *item = guides->takeItem(row);
        guides->insertItem(row + step, item); guides->setCurrentRow(row + step); refresh();
    };
    QObject::connect(guideUp, &QPushButton::clicked, &dialog, [&] { moveGuide(-1); });
    QObject::connect(guideDown, &QPushButton::clicked, &dialog, [&] { moveGuide(1); });
    // Gli indici del catalogo restano stabili per le corrispondenze. Soltanto
    // le righe presenti, nel loro ordine, entrano nell'anteprima e nella feature.
    const auto removeRow = [&](QListWidget *items, int row) {
        if (row < 0) return;
        if (items == guides && graphicalTarget == 3) {
            viewport->cancelReferencePick();
            viewport->setReferenceMarks({});
            setGraphicalTarget(0);
        }
        delete items->takeItem(row);
        if (items == guides) syncGuideControls();
        refresh();
    };
    QObject::connect(removeGuide, &QPushButton::clicked, &dialog, [&] { removeRow(guides, guides->currentRow()); });
    QObject::connect(removeSection, &QPushButton::clicked, &dialog, [&] { removeRow(list, list->currentRow()); });
    const auto toggleSection = [&](const GeometryRef &ref) {
        for (int row = 0; row < list->count(); ++row)
            if (sameRef(sectionRefs.at(list->item(row)->data(Qt::UserRole + 1).toInt()), ref))
                return removeRow(list, row);
        list->setCurrentItem(appendSection(ref));
        refresh();
    };
    const auto selectGuide = [&](int kind, int index, bool toggle = true) {
        for (int row = 0; row < guides->count(); ++row) {
            auto *item = guides->item(row);
            if (item->data(Qt::UserRole).toInt() != kind || item->data(Qt::UserRole + 1).toInt() != index) continue;
            if (toggle) return removeRow(guides, row);
            guides->setCurrentItem(item);
            return;
        }
        // Una catena parziale sostituisce la selezione dello schizzo intero e viceversa.
        for (int row = guides->count() - 1; row >= 0; --row) {
            const auto *item = guides->item(row);
            const int previous = item->data(Qt::UserRole).toInt();
            const int key = item->data(Qt::UserRole + 1).toInt();
            if ((kind == 1 && previous == 0 && key == partialSelections.at(index).sketch)
                || (kind == 0 && previous == 1 && partialSelections.at(key).sketch == index))
                delete guides->takeItem(row);
        }
        guides->setCurrentItem(appendGuide(kind, index));
        syncGuideControls();
        refresh();
    };
    const auto selectPartialGuide = [&](const SketchPathRef &path, bool toggle) {
        int index = partialSelections.indexOf(path);
        if (index < 0) {
            index = partialSelections.size();
            partialSelections.append(path);
        }
        selectGuide(1, index, toggle);
    };
    const auto addChainMember = [&](const GeometryRef &ref) {
        if (ref.kind != 7 || ref.index < 0 || ref.index >= sketches.size() || ref.element.element < 0
            || (ref.element.kind != 0 && ref.element.kind != 1)
            || !isSketchEntityVisible(sketches.at(ref.index), ref.element.kind, ref.element.element, false)
            || (draftChain.sketch >= 0 && draftChain.sketch != ref.index)) {
            const auto message = QStringLiteral("Scegli singoli tratti dello stesso schizzo.");
            if (graphicalTarget == sectionChainTarget) chainStatus->setText(message);
            else pickStatus->setText(message);
            return;
        }
        draftChain.sketch = ref.index;
        auto &members = ref.element.kind == 0 ? draftChain.segments : draftChain.curves;
        if (!members.removeOne(ref.element.element)) members.append(ref.element.element);
        QVector<GeometryRef> marks;
        const auto mark = [&](const QVector<int> &indices, int kind) {
            for (int index : indices) {
                GeometryRef member;
                member.kind = 7; member.index = ref.index; member.element = {kind, index, -1};
                marks.append(member);
            }
        };
        mark(draftChain.segments, 0);
        mark(draftChain.curves, 1);
        if (marks.isEmpty()) draftChain.sketch = -1;
        viewport->setReferenceMarks(marks);
        if (graphicalTarget == sectionChainTarget) {
            addSectionChain->setEnabled(marks.size() >= 2);
            resetSectionChain->setEnabled(!marks.isEmpty());
            if (marks.isEmpty()) resetDraft();
            else chainStatus->setText(marks.size() == 1
                ? QStringLiteral("Un tratto selezionato. Scegline uno adiacente.")
                : QStringLiteral("%1 tratti selezionati. Un secondo clic rimuove il tratto.").arg(marks.size()));
            return;
        }
        addChain->setEnabled(marks.size() >= 2);
        pickStatus->setText(QStringLiteral("Tratti selezionati: %1. Un secondo clic rimuove un tratto.").arg(marks.size()));
    };
    const auto curveRoles = [&](int target) {
        int roles = ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine;
        if (target == sectionChainTarget) roles |= ForgeCad::kLoftChainRole;
        if (target == 1) {
            roles |= ForgeCad::DatumRolePoint;
            if (sectionScope->currentIndex() == 0) roles |= ForgeCad::kLoftWholeSketchRole;
        }
        return roles;
    };
    const auto sectionError = [&](const GeometryRef &ref) -> QString {
        ExtrusionObject candidate;
        candidate.loftSections = {ref};
        try {
            ForgeCad::resolveLoftSections(candidate, replaced, sketches, viewport->extrusions());
            return {};
        } catch (const std::exception &e) {
            return QString::fromUtf8(e.what()).section(QStringLiteral(" [[loft-section="), 0, 0);
        }
    };
    const auto armGraphicalPick = [&](int target) {
        if (target == 1 && sectionScope->currentIndex() == 2) target = sectionChainTarget;
        endControls.stop();
        setGraphicalTarget(target);
        viewport->cancelReferencePick();
        viewport->setReferencePickCallback([&](bool picked,GeometryRef ref) {
            if (!picked) { setGraphicalTarget(0); return; }
            if (graphicalTarget == chainTarget || graphicalTarget == sectionChainTarget) {
                addChainMember(ref);
                viewport->beginReferencePick(curveRoles(graphicalTarget), replaced);
                return;
            }
            if (graphicalTarget == 3) {
                auto *item = guides->currentItem(); if (!item) return;
                auto &condition = crossConditions[item->data(Qt::UserRole + 6).toInt()];
                const int role = condition.mode == 1 ? ForgeCad::DatumRolePlane : ForgeCad::DatumRoleFace;
                if (!(ForgeCad::geometryRefRoles(ref, sketches) & role)) { pickStatus->setText(QStringLiteral("Scegli un appoggio del tipo richiesto.")); return; }
                int existing = -1;
                for (int i=0;i<condition.references.size();++i) if(sameRef(condition.references[i],ref)) existing=i;
                if (existing >= 0) condition.references.removeAt(existing);
                else { if(condition.mode==1)condition.references.clear(); condition.references.append(ref); }
                viewport->setReferenceMarks(condition.references); syncGuideControls(); refresh();
                viewport->beginReferencePick(role,replaced); return;
            }
            std::vector<ForgeCad::Kernel::PathSegment> path; QString reason;
            const int owner=replaced<0?viewport->extrusions().size():replaced;
            bool valid=false;
            if(graphicalTarget==1) {
                reason = sectionError(ref);
                valid = reason.isEmpty();
            } else valid=ForgeCad::geometryRefPath(ref,owner,sketches,viewport->extrusions(),path,&reason);
            if(!valid) {
                pickStatus->setText(reason);
            } else if (graphicalTarget == 1) {
                toggleSection(ref);
            } else if (graphicalTarget == 2 && ref.kind == 7 && ref.element.kind == -1) {
                selectGuide(0, ref.index);
            } else if (graphicalTarget == 2) {
                int index = 0;
                while (index < edgeGuides.size() && !sameRef(edgeGuides.at(index), ref)) ++index;
                if (index == edgeGuides.size()) edgeGuides.append(ref);
                selectGuide(2, index);
            }
            if (graphicalTarget) viewport->beginReferencePick(curveRoles(graphicalTarget), replaced);
        });
        const auto *item=guides->currentItem();
        const int supportMode=item?crossConditions.at(item->data(Qt::UserRole+6).toInt()).mode:0;
        const int role=target==3?(supportMode==1?ForgeCad::DatumRolePlane:ForgeCad::DatumRoleFace)
                                :curveRoles(target);
        const QString reason=viewport->beginReferencePick(role,replaced);
        QString instruction = QStringLiteral("Scegli in vista o nella storyboard.\nEspandi lo schizzo per i singoli tratti.\nUn secondo clic rimuove. Esc termina.");
        if (target == 3 && supportMode == 2)
            instruction = QStringLiteral("Scegli le facce adiacenti alla guida.\nUsa funzioni precedenti alla Loft o riordina\nla storia rispettando le dipendenze. Esc termina.");
        if (target == sectionChainTarget)
            instruction = QStringLiteral("Scegli i tratti e premi Aggiungi sezione. Esc annulla la scelta.");
        if (target == chainTarget)
            instruction = QStringLiteral("Scegli tratti adiacenti dello stesso schizzo.\nPremi Aggiungi guida. Esc annulla la scelta.");
        if (!reason.isEmpty()) setGraphicalTarget(0);
        pickStatus->setText(reason.isEmpty() ? instruction : reason);
    };
    for(const QString &name : {QStringLiteral("surfaceStartFacesPick"),QStringLiteral("surfaceEndFacesPick")})
        QObject::connect(dialog.findChild<QPushButton *>(name),&QPushButton::clicked,&dialog,[&, name] {
            setGraphicalTarget(0);
            auto *pick = dialog.findChild<QPushButton *>(name);
            if (pick->isChecked()) dialog.setActiveStep(pick, name.contains("Start") ? QStringLiteral("Appoggio iniziale") : QStringLiteral("Appoggio finale"));
        });
    QObject::connect(crossPick, &QPushButton::clicked, &dialog, [&] { armGraphicalPick(3); });
    pickSections->setCheckable(true); pickGuides->setCheckable(true);
    QObject::connect(sectionScope, &QComboBox::currentIndexChanged, &dialog, [&] { armGraphicalPick(1); });
    QObject::connect(pickSections, &QPushButton::clicked, &dialog, [&] { armGraphicalPick(1); });
    QObject::connect(pickGuides, &QPushButton::clicked, &dialog, [&] { armGraphicalPick(2); });
    QObject::connect(pickChain, &QPushButton::clicked, &dialog, [&](bool checked) {
        if (checked) armGraphicalPick(chainTarget);
        else {
            viewport->cancelReferencePick();
            setGraphicalTarget(0);
        }
    });
    QObject::connect(resetSectionChain, &QPushButton::clicked, &dialog, resetDraft);
    QObject::connect(addSectionChain, &QPushButton::clicked, &dialog, [&] {
        if (graphicalTarget != sectionChainTarget || draftChain.sketch < 0) return;
        GeometryRef ref;
        ref.kind = 7;
        ref.index = draftChain.sketch;
        ref.featureId = sketches.at(ref.index).storyId;
        ref.element.kind = GeometryRef::Chain;
        // Ordine canonico per riconoscere la stessa selezione anche se
        // cliccata al contrario. Il profilo viene orientato dalla geometria.
        const auto appendMembers = [&](QVector<int> ids, int kind) {
            std::sort(ids.begin(), ids.end());
            for (int id : std::as_const(ids)) ref.sketchChain.append({kind, id, -1});
        };
        appendMembers(draftChain.segments, 0);
        appendMembers(draftChain.curves, 1);
        const auto error = sectionError(ref);
        if (!error.isEmpty()) {
            chainStatus->setText(error);
            return;
        }
        for (int row = 0; row < list->count(); ++row) {
            if (sameRef(sectionRefs.at(list->item(row)->data(Qt::UserRole + 1).toInt()), ref)) {
                list->setCurrentRow(row);
                resetDraft();
                chainStatus->setText(QStringLiteral("Questa sezione è già nell’elenco."));
                return;
            }
        }
        list->setCurrentItem(appendSection(ref));
        resetDraft();
        refresh();
    });
    QObject::connect(addChain, &QPushButton::clicked, &dialog, [&] {
        if (draftChain.sketch < 0) return;
        auto selection = draftChain;
        std::sort(selection.segments.begin(), selection.segments.end());
        std::sort(selection.curves.begin(), selection.curves.end());
        std::vector<ForgeCad::Kernel::PathSegment> path;
        QString reason;
        if (!ForgeCad::sketchPath(ForgeCad::sketchPathSubset(sketches.at(selection.sketch), selection), path, &reason)) {
            pickStatus->setText(reason);
            return;
        }
        if (path.empty() || ForgeCad::Kernel::distance(path.front().curve->point(path.front().range.lo),
                path.back().curve->point(path.back().range.hi)) <= ForgeCad::sketchConnectionTolerance()) {
            pickStatus->setText(QStringLiteral("La guida deve essere una catena aperta."));
            return;
        }
        viewport->cancelReferencePick();
        setGraphicalTarget(0);
        selectPartialGuide(selection, false);
        pickStatus->setText(QStringLiteral("Guida aggiunta."));
    });
    viewport->setSketchPickCallback([&](int sketch) {
        if (graphicalTarget != 1) return;
        GeometryRef ref;
        ref.kind = 7;
        ref.index = sketch;
        toggleSection(ref);
    });
    viewport->setSketchEntityPickCallback([&](int sketch, int kind, int entity) {
        if (graphicalTarget != 2) return;
        QVector<SketchPathRef> components = ForgeCad::sketchPathComponents(sketches.at(sketch));
        for (SketchPathRef &path : components) path.sketch = sketch;
        for (const SketchPathRef &path : components) {
            if (!(kind == 0 ? path.segments : path.curves).contains(entity)) continue;
            selectPartialGuide(path, true);
            pickStatus->setText(QStringLiteral("Elenco delle guide aggiornato."));
            break;
        }
    });
    QObject::connect(&dialog, &QDialog::finished, viewport, [viewport] {
        viewport->cancelReferencePick(); viewport->setReferencePickCallback({});
        viewport->setReferenceMarks({});
        viewport->setSketchPickCallback({}); viewport->setSketchEntityPickCallback({});
    });
    QObject::connect(ruledBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(mergeFacesBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(surfaceBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(guideContinuity, &QComboBox::currentIndexChanged, &dialog, changeGuideCondition);
    QObject::connect(guideInfluence, &QDoubleSpinBox::valueChanged, &dialog, changeGuideCondition);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, footer);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    footerLayout->addWidget(buttons);
    dialogLayout->addWidget(footer);
    QTimer::singleShot(0, &dialog, [&dialog, parent] {
        if (dialog.isEmbedded()) {
            dialog.placeAtLeft();
            return;
        }
        const QPoint parentCentre = parent ? parent->mapToGlobal(parent->rect().center()) : QCursor::pos();
        QScreen *screen = QGuiApplication::screenAt(parentCentre);
        if (!screen) screen = QGuiApplication::primaryScreen();
        if (!screen) return;
        const QRect available = screen->availableGeometry();
        const int margin = 16;
        dialog.resize(qMin(dialog.width(), available.width() - 2 * margin),
                      qMin(dialog.height(), available.height() - 2 * margin));
        const int x = available.left() + margin;
        const int y = qBound(available.top() + margin, parentCentre.y() - dialog.height() / 2,
                             available.bottom() - dialog.height() - margin + 1);
        dialog.move(x, y);
    });
    scroll->ensureVisible(0, 0);
    refresh();
    const auto validate = [&] {
        const ExtrusionObject d = current();
        if (graphicalTarget == sectionChainTarget && !draftChain.empty())
            return QStringLiteral("Premi Aggiungi sezione oppure Azzera tratti prima di confermare.");
        if (d.loftSections.size() < 2) return QStringLiteral("Scegli almeno due sezioni (schizzi, bordi o punti alle estremita).");
        for (const auto &section : d.loftSections) {
            if (!section.isSketchChain()) continue;
            if (d.loftGuides.contains(section.index))
                return QStringLiteral("Lo schizzo intero della guida contiene tratti della sezione.");
            for (const auto &guide : d.loftEdgeGuides)
                if (guide.kind == 7 && guide.index == section.index && section.sketchChain.contains(guide.element))
                    return QStringLiteral("Un tratto non può essere insieme sezione e guida.");
            for (const auto &path : d.loftGuidePaths) if (path.sketch == section.index)
                for (const auto &member : section.sketchChain)
                    if ((member.kind == 0 ? path.segments : path.curves).contains(member.element))
                        return QStringLiteral("Un tratto non può essere insieme sezione e guida.");
        }
        for(const auto &section : d.loftSections)
            for(const auto &guide : d.loftEdgeGuides)
                if(sameRef(section,guide) || (section.kind==7 && section.element.kind==-1 && guide.kind==7 && section.index==guide.index))
                    return QStringLiteral("Una curva non può essere insieme sezione e guida.");
        for (int sketch : d.loftGuides)
            if (d.loftSketches.contains(sketch))
                return QStringLiteral("Uno schizzo non può essere insieme sezione e curva guida.");
        for (const SketchPathRef &path : d.loftGuidePaths)
            if (d.loftSketches.contains(path.sketch)) return QStringLiteral("Uno schizzo non può essere insieme sezione e curva guida.");
        return apply(d);
    };
    return runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, validate,
                            [&] { armGraphicalPick(1); });
}

bool thickenDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                          const std::function<QString(const ExtrusionObject &)> &apply) {
    QVector<int> candidates = viewport->resultBodiesBefore(replaced);
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](int i) { return !viewport->extrusions().at(i).forgeBody; }), candidates.end());
    if (initial.firstBody >= 0 && initial.firstBody < viewport->extrusions().size() && viewport->extrusions().at(initial.firstBody).forgeBody
        && (replaced < 0 || initial.firstBody < replaced) && !candidates.contains(initial.firstBody))
        candidates.append(initial.firstBody);
    if (candidates.isEmpty()) {
        QMessageBox::information(window, title, QStringLiteral("Crea prima una superficie da ispessire."));
        return false;
    }
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::Thicken;
    if (!candidates.contains(definition.firstBody)) {
        // Di partenza l'ultima superficie, altrimenti l'ultimo corpo.
        definition.firstBody = candidates.last();
        for (int i : candidates)
            if (viewport->extrusions().at(i).forgeBody->isSheet()) definition.firstBody = i;
    }
    if (!(definition.distance > 0.0)) definition.distance = 1.0;
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("thicken"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *bodyBox = new QComboBox(&dialog);
    for (int i : candidates) bodyBox->addItem(logicalBodyLabel(viewport, i));
    bodyBox->setCurrentIndex(candidates.indexOf(definition.firstBody));
    auto *faces = new QPushButton(QStringLiteral("Scegli facce"), &dialog);
    configurePickStep(faces);
    auto *all = new QPushButton(QStringLiteral("Tutta la superficie"), &dialog);
    auto *faceCount = new QLabel(&dialog);
    auto *thickness = new ForgeCad::ExpressionSpinBox(&dialog);
    thickness->setDecimals(6);
    thickness->setRange(1e-6, 1e6);
    thickness->setValue(definition.distance);
    thickness->setKeyboardTracking(false);
    auto *sideBox = new QComboBox(&dialog);
    sideBox->addItems({QStringLiteral("Nel verso della direzione"), QStringLiteral("Nel verso opposto"), QStringLiteral("Meta' per parte")});
    sideBox->setCurrentIndex(qBound(0, definition.thickenSide, 2));
    auto *directionBox = new QComboBox(&dialog);
    directionBox->addItems({QStringLiteral("Normale della superficie"), QStringLiteral("Asse X"), QStringLiteral("Asse Y"), QStringLiteral("Asse Z"),
                            QStringLiteral("Riferimento nella vista")});
    const GeometryRef &startDirection = definition.thickenDirection;
    directionBox->setCurrentIndex(startDirection.kind < 0 ? 0 : startDirection.kind == 2 ? 1 + qBound(0, startDirection.index, 2) : 4);
    auto *directionPick = new QPushButton(QStringLiteral("Scegli retta, piano o faccia"), &dialog);
    configurePickStep(directionPick);
    auto *directionLabel = new QLabel(&dialog);
    directionLabel->setWordWrap(true);
    directionLabel->setMaximumWidth(360);
    auto *status = new FunctionMessage(&dialog);
    form->addRow(QStringLiteral("Corpo:"), bodyBox);
    form->addRow(QStringLiteral("Facce:"), faces);
    form->addRow(faceCount);
    form->addRow(all);
    form->addRow(QStringLiteral("Spessore:"), thickness);
    form->addRow(QStringLiteral("Direzione:"), directionBox);
    form->addRow(directionPick);
    form->addRow(directionLabel);
    form->addRow(QStringLiteral("Lato:"), sideBox);
    form->addRow(wrappedNote(QStringLiteral("Lungo la normale: superficie a distanza e pareti lungo la normale ai bordi; le facce devono essere unite da "
                                            "spigoli tangenti. Nei raccordi interni su appoggio piano il kernel puo' rifilare le superfici oltre il raggio. Lungo una direzione (asse, retta, "
                                            "normale di un piano o di una faccia piana): copia traslata e pareti estruse, esatte, anche con spigoli vivi; "
                                            "ogni retta parallela alla direzione deve incontrare la superficie una volta sola. Tutta la superficie diventa "
                                            "un solido nello stesso corpo; facce scelte di un corpo danno un corpo nuovo."), &dialog));
    form->addRow(status);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    PreviewScope scope(viewport, dialog, form, replaced);
    int picking = 0;  // 1 facce, 2 direzione
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.firstBody = candidates.at(bodyBox->currentIndex());
        d.distance = thickness->value();
        d.thickenSide = sideBox->currentIndex();
        return d;
    };
    const auto refresh = [&] {
        faceCount->setText(definition.offsetFaces.isEmpty() ? QStringLiteral("tutta la superficie")
                                                            : QStringLiteral("%1 facce scelte").arg(definition.offsetFaces.size()));
        faces->setChecked(picking == 1);
        directionPick->setChecked(picking == 2);
        directionPick->setVisible(directionBox->currentIndex() == 4);
        directionLabel->setText(definition.thickenDirection.kind < 0 ? QStringLiteral("normale delle facce")
                                                                     : ForgeCad::geometryRefText(definition.thickenDirection, viewport->sketches(), viewport->extrusions()));
        QVector<GeometryRef> marks;
        for (const EdgePoint &point : definition.offsetFaces) {
            GeometryRef r;
            r.kind = 5;
            r.index = candidates.at(bodyBox->currentIndex());
            r.point = point;
            marks.append(r);
        }
        if (definition.thickenDirection.kind >= 0) marks.append(definition.thickenDirection);
        viewport->setReferenceMarks(marks);
        if (picking) {
            scope.label->setText(QStringLiteral("termina la scelta per vedere l'anteprima"));
            viewport->clearPreview();
            if (picking == 1 && (directionBox->currentIndex() != 4 || definition.thickenDirection.kind >= 0))
                viewport->updateOffsetDirection(current(), replaced);
            return;
        }
        if (directionBox->currentIndex() == 4 && definition.thickenDirection.kind < 0) {
            scope.label->setText(QStringLiteral("scegli la direzione nella vista"));
            viewport->clearPreview();
            return;
        }
        scope.request(current());
    };
    const auto beginPick = [&](int mode) {
        viewport->cancelReferencePick();
        picking = mode;
        const int roles = mode == 1 ? ForgeCad::DatumRoleFace : ForgeCad::DatumRoleLine | ForgeCad::DatumRolePlane | ForgeCad::DatumRoleFace;
        const QString error = viewport->beginReferencePick(roles, replaced);
        if (!error.isEmpty()) {
            picking = 0;
            status->setText(error);
        } else {
            status->setText(mode == 1 ? QStringLiteral("Clicca le facce; un secondo clic le toglie. Esc termina la scelta.")
                                      : QStringLiteral("Clicca una retta, un asse, un piano o una faccia piana: la direzione e' la retta o la normale."));
        }
        refresh();
    };
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        const int mode = picking;
        picking = 0;
        if (!picked) {
            status->clear();
            refresh();
            return;
        }
        if (mode == 2) {
            ForgeCad::ResolvedRef resolved;
            QString error;
            if (ForgeCad::resolveGeometryRef(ref, replaced < 0 ? viewport->extrusions().size() : replaced, viewport->sketches(), viewport->extrusions(),
                                             resolved, &error)
                && (resolved.hasLine || resolved.hasPlane)) {
                definition.thickenDirection = ref;
                status->clear();
            } else {
                status->setText(error.isEmpty() ? QStringLiteral("Il riferimento deve essere una retta, un piano o una faccia piana.") : error);
            }
        } else if (mode == 1) {
            const int body = ref.kind == 5 ? resultBodyForPick(viewport, candidates, ref.index) : -1;
            if (body != candidates.at(bodyBox->currentIndex())) {
                status->setText(QStringLiteral("Scegli una faccia del corpo indicato nel pannello."));
            } else {
                const auto &shape = *viewport->extrusions().at(body).forgeBody;
                const auto face = ForgeCad::resolveFaceReference(shape, ref.point, 1e-6);
                int existing = -1;
                for (int i = 0; i < definition.offsetFaces.size(); ++i)
                    if (ForgeCad::resolveFaceReference(shape, definition.offsetFaces.at(i), 1e-6) == face) existing = i;
                if (face.valid()) {
                    if (existing >= 0) definition.offsetFaces.remove(existing);
                    else definition.offsetFaces.append(ref.point);
                }
            }
            // Scelta continua: l'anteprima parte alla fine.
            picking = 1;
            const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);
            if (!error.isEmpty()) {
                picking = 0;
                status->setText(error);
            }
        }
        refresh();
    });
    QObject::connect(faces, &QPushButton::clicked, &dialog, [&] {
        if (picking == 1) {
            viewport->cancelReferencePick();
            picking = 0;
            status->clear();
            refresh();
        } else {
            beginPick(1);
        }
    });
    QObject::connect(directionPick, &QPushButton::clicked, &dialog, [&] {
        if (picking == 2) {
            viewport->cancelReferencePick();
            picking = 0;
            refresh();
        } else {
            beginPick(2);
        }
    });
    QObject::connect(all, &QPushButton::clicked, &dialog, [&] {
        definition.offsetFaces.clear();
        refresh();
    });
    QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        viewport->cancelReferencePick();
        picking = 0;
        definition.offsetFaces.clear();
        refresh();
    });
    QObject::connect(directionBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        const int index = directionBox->currentIndex();
        if (index == 4) {
            beginPick(2);
            return;
        }
        viewport->cancelReferencePick();
        picking = 0;
        definition.thickenDirection = {};
        if (index >= 1) {
            definition.thickenDirection.kind = 2;
            definition.thickenDirection.index = index - 1;
        }
        refresh();
    });
    QObject::connect(thickness, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(sideBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        viewport->cancelReferencePick();
        picking = 0;
        if (directionBox->currentIndex() == 4 && definition.thickenDirection.kind < 0)
            return QStringLiteral("Scegli la direzione nella vista.");
        return apply(current());
    };
    QTimer::singleShot(0, &dialog, refresh);
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit);
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    return accepted;
}

bool offsetDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                         const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    const bool shell = initial.feature == BodyFeature::Shell;
    const bool deleteFace = initial.feature == BodyFeature::DeleteFace;
    // Eliminazione e guscio: le facce scelte si tolgono.
    const bool removal = deleteFace || shell;
    QVector<int> candidates = viewport->resultBodiesBefore(replaced);  // solo i corpi esistenti, non gli stadi intermedi
    if (shell) candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](int k) { return !bodies.at(k).solid; }), candidates.end());
    if (replaced >= 0 && initial.firstBody >= 0 && initial.firstBody < replaced && !candidates.contains(initial.firstBody)) {
        candidates.append(initial.firstBody);
        std::sort(candidates.begin(), candidates.end());
    }
    if (candidates.isEmpty()) {
        QMessageBox::information(window, title, shell ? QStringLiteral("Nella scena non ci sono solidi da svuotare.")
                                                      : QStringLiteral("Nella scena non ci sono solidi o superfici."));
        return false;
    }
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = shell ? BodyFeature::Shell : removal ? BodyFeature::DeleteFace : BodyFeature::SurfaceOffset;
    // Senza un corpo selezionato prima del comando lo da' la prima faccia
    // cliccata (come per i raccordi): fino ad allora niente anteprima.
    bool waiting = replaced < 0 && !candidates.contains(definition.firstBody);
    if (waiting) definition.firstBody = candidates.last();
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(shell ? QStringLiteral("shell") : removal ? QStringLiteral("delete-face") : QStringLiteral("surface-offset"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    QComboBox *bodyBox = nullptr;
    if (!deleteFace) {
        bodyBox = new QComboBox(&dialog);
        bodyBox->setObjectName(QStringLiteral("offsetBody"));
        for (int index : candidates) bodyBox->addItem(resultBodyLabel(viewport, index, false));  // i corpi, non le funzioni
        bodyBox->setCurrentIndex(int(candidates.indexOf(definition.firstBody)));
        bodyBox->setEnabled(replaced < 0);
    }
    auto *facesLabel = new QLabel(&dialog);
    facesLabel->setWordWrap(true);
    auto *pickButton = new QPushButton(QStringLiteral("Scegli le facce nella vista"), &dialog);
    configurePickStep(pickButton);
    pickButton->setToolTip(QStringLiteral("Ogni clic su una faccia del corpo la aggiunge o la toglie; Esc nella vista termina la scelta"));
    auto *clearButton = new QPushButton(QStringLiteral("Tutte le facce"), &dialog);
    clearButton->setToolTip(QStringLiteral("Toglie la scelta: l'offset vale per tutte le facce del corpo"));
    auto *faceRow = new QWidget(&dialog);
    auto *faceLayout = new QHBoxLayout(faceRow);
    faceLayout->setContentsMargins(0, 0, 0, 0);
    faceLayout->addWidget(pickButton, 1);
    faceLayout->addWidget(clearButton);
    auto *distanceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    distanceBox->setDecimals(6);
    distanceBox->setRange(0.0, 100000.0);
    distanceBox->setObjectName(QStringLiteral("offsetDistance"));
    distanceBox->setValue(removal && definition.distance == 0.0 ? 1.0 : std::fabs(definition.distance));
    distanceBox->setKeyboardTracking(false);
    auto *flipButton = new QPushButton(ForgeCad::commandIcon(QStringLiteral("reverseDirection")), QStringLiteral("Inverti il verso"), &dialog);
    flipButton->setCheckable(true);
    flipButton->setChecked(definition.distance < 0.0);
    flipButton->setToolTip(QStringLiteral("Spento: verso l'esterno (lungo la normale uscente); acceso: verso l'interno"));
    if (bodyBox) form->addRow(QStringLiteral("Corpo:"), bodyBox);
    form->addRow(QStringLiteral("Facce:"), facesLabel);
    form->addRow(QString(), faceRow);
    if (shell) {
        flipButton->hide();
        clearButton->setText(QStringLiteral("Azzera"));
        clearButton->setToolTip(QStringLiteral("Nessuna apertura: il solido resta chiuso con una cavita' interna"));
        form->addRow(QStringLiteral("Spessore:"), distanceBox);
        form->addRow(wrappedNote(QStringLiteral("Il solido si svuota lasciando pareti dello spessore dato verso l'interno; "
                                                "le facce scelte si tolgono e fanno l'apertura (nessuna: cavita' chiusa). "
                                                "Clicca un altro solido nella vista per cambiarlo."), &dialog));
    } else if (removal) {
        distanceBox->hide();
        flipButton->hide();
        clearButton->setText(QStringLiteral("Azzera"));
        clearButton->setToolTip(QStringLiteral("Toglie tutte le facce scelte"));
        form->addRow(wrappedNote(QStringLiteral("Le facce scelte si tolgono dal corpo: un solido diventa una superficie aperta "
                                                "(le facce restanti, cucite lungo gli spigoli comuni). "
                                                "Clicca un altro corpo nella vista per cambiarlo."), &dialog));
    } else {
        form->addRow(QStringLiteral("Distanza (0 = copia):"), distanceBox);
        form->addRow(QString(), flipButton);
        form->addRow(wrappedNote(QStringLiteral("A distanza zero si copiano esattamente le facce, conservando i bordi comuni. "
                                               "Il corpo originale resta disponibile. Per l'offset, con la cucitura attiva "
                                               "i bordi comuni vengono estesi e rifilati; disattivandola gli spigoli vivi si separano."), &dialog));
    }
    auto *sewBox = new QCheckBox(QStringLiteral("Mantieni la cucitura (estendi e rifila)"), &dialog);
    sewBox->setChecked(definition.offsetSew);
    sewBox->setVisible(!removal);
    if (!removal) form->addRow(sewBox);
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    form->addRow(status);
    addPreviewInspection(viewport, dialog, form);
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
        if (bodyBox) d.firstBody = candidates.at(bodyBox->currentIndex());
        d.offsetSew = sewBox->isChecked();
        d.distance = (flipButton->isChecked() ? -1.0 : 1.0) * distanceBox->value();
        return d;
    };
    // Faccia del corpo di un riferimento (per togliere una faccia gia' scelta).
    const auto faceOf = [&](const EdgePoint &point) {
        const ExtrusionObject &body = viewport->extrusions().at(definition.firstBody);
        if (!body.forgeBody) return ForgeCad::Kernel::FaceId();
        return ForgeCad::resolveFaceReference(*body.forgeBody, point, 1e-6);
    };
    const auto refresh = [&] {
        sewBox->setEnabled(removal || distanceBox->value() != 0.0);
        flipButton->setEnabled(removal || distanceBox->value() != 0.0);
        if (waiting) {
            if (shell) viewport->setPickBodies(picking ? candidates : QVector<int>());
            facesLabel->setText(QStringLiteral("clicca nella vista una faccia del corpo"));
            pickButton->setChecked(picking);
            viewport->setReferenceMarks({});
            if (picking) setStatus(QStringLiteral("Clicca una faccia: sceglie anche il corpo. Esc nella vista termina la scelta."), false);
            scope->label->setText(QStringLiteral("scegli il corpo cliccandone una faccia"));
            viewport->clearPreview();
            return;
        }
        facesLabel->setText(definition.offsetFaces.isEmpty()
                                ? (shell ? QStringLiteral("nessuna apertura") : removal ? QStringLiteral("nessuna faccia scelta") : QStringLiteral("tutte le facce del corpo"))
                                : QStringLiteral("%1 facce scelte").arg(definition.offsetFaces.size()));
        // Il guscio conserva il vecchio isolamento dei candidati. Elimina facce
        // lascia invece invariata la vista: i corpi nascosti restano nascosti e
        // non intercettano il picking di un corpo visibile racchiuso al loro interno.
        if (shell) viewport->setPickBodies(picking ? candidates : QVector<int>());
        pickButton->setChecked(picking);
        QVector<GeometryRef> marks;
        for (const EdgePoint &point : definition.offsetFaces) {
            GeometryRef ref;
            ref.kind = 5;
            ref.index = definition.firstBody;
            ref.point = point;
            marks.append(ref);
        }
        viewport->setReferenceMarks(marks);
        if (picking) setStatus(QStringLiteral("Clicca le facce del corpo (di nuovo per toglierle); Esc nella vista termina la scelta."), false);
        if (removal) {
            if (picking) {
                scope->label->setText(QStringLiteral("scelta delle facce (Esc nella vista per l'anteprima)"));
                viewport->clearPreview();
            } else if (definition.offsetFaces.isEmpty() && !shell) {
                scope->label->setText(QStringLiteral("scegli le facce da eliminare"));
                viewport->clearPreview();
            } else if (shell && !(distanceBox->value() > 0.0)) {
                setStatus(QStringLiteral("Lo spessore deve essere maggiore di zero."), true);
                scope->label->setText(QStringLiteral("scegli uno spessore maggiore di zero"));
                viewport->clearPreview();
            } else {
                setStatus(QString(), false);
                scope->request(current());
            }
            return;
        }
        scope->request(current());
    };
    const auto startPicking = [&] {
        const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);
        picking = error.isEmpty();
        if (!picking) setStatus(error, true);
    };
    const auto installPicker = [&] {
        viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
            if (!picked) {
                picking = false;
                setStatus(QString(), false);
                refresh();
                return;
            }
            const int body = ref.kind == 5 ? resultBodyForPick(viewport, candidates, ref.index) : -1;
            if (body < 0) {
                setStatus(QStringLiteral("Serve una faccia di un corpo adatto (in questo punto della storia)."), true);
            } else {
                ref.index = body;
                if (waiting) definition.offsetFaces.clear();
                waiting = false;
                if (ref.index != definition.firstBody && replaced >= 0) {
                    setStatus(QStringLiteral("In modifica il corpo resta quello della funzione."), true);
                    startPicking();
                    refresh();
                    return;
                }
                if (ref.index != definition.firstBody) {
                    // Le facce di un altro corpo: la scelta riparte da li'.
                    definition.offsetFaces.clear();
                    definition.firstBody = ref.index;
                    if (bodyBox) {
                        const QSignalBlocker blocker(bodyBox);
                        bodyBox->setCurrentIndex(int(candidates.indexOf(ref.index)));
                    }
                }
                const ForgeCad::Kernel::FaceId face = faceOf(ref.point);
                int existing = -1;
                for (int k = 0; k < definition.offsetFaces.size() && existing < 0; ++k)
                    if (face.valid() && faceOf(definition.offsetFaces.at(k)) == face) existing = k;
                if (existing >= 0) definition.offsetFaces.remove(existing);
                else definition.offsetFaces.append(ref.point);
                setStatus(QString(), false);
            }
            startPicking();  // si continua a scegliere
            refresh();
        });
    };
    QObject::connect(pickButton, &QPushButton::clicked, &dialog, [&] {
        if (picking) {
            viewport->cancelReferencePick();
            picking = false;
            setStatus(QString(), false);
        } else {
            startPicking();
        }
        refresh();
    });
    QObject::connect(clearButton, &QPushButton::clicked, &dialog, [&] {
        definition.offsetFaces.clear();
        refresh();
    });
    if (bodyBox)
        QObject::connect(bodyBox, &QComboBox::currentIndexChanged, &dialog, [&] {
            waiting = false;
            definition.firstBody = candidates.at(bodyBox->currentIndex());
            definition.offsetFaces.clear();
            refresh();
        });
    QObject::connect(sewBox, &QCheckBox::toggled, &dialog, refresh);
    QObject::connect(flipButton, &QPushButton::toggled, &dialog, refresh);
    QObject::connect(distanceBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        if (waiting) return QStringLiteral("Clicca prima nella vista una faccia del corpo.");
        if (removal && !shell && definition.offsetFaces.isEmpty())
            return QStringLiteral("Scegli almeno una faccia da eliminare.");
        if (removal && picking) {
            viewport->cancelReferencePick();
            picking = false;
            refresh();
        }
        if (shell && !(distanceBox->value() > 0.0))
            return QStringLiteral("Lo spessore deve essere maggiore di zero.");
        return apply(current());
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        installPicker();
        if (replaced < 0) startPicking();
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    viewport->setPickBodies({});
    scope.reset();
    return accepted;
}

bool ruledDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                        const std::function<QString(const ExtrusionObject &)> &apply) {
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::Ruled;
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("ruled"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *firstButton = new QPushButton(QStringLiteral("Scegli nella vista"), &dialog);
    auto *secondButton = new QPushButton(QStringLiteral("Scegli nella vista"), &dialog);
    for (QPushButton *button : {firstButton, secondButton}) configurePickStep(button);
    auto *firstLabel = new GeometryReferenceList(dialog, viewport, QStringLiteral("ruledFirstEdges"));
    auto *secondLabel = new GeometryReferenceList(dialog, viewport, QStringLiteral("ruledSecondEdges"));
    auto *firstClear = new QPushButton(QStringLiteral("Azzera"), &dialog), *secondClear = new QPushButton(QStringLiteral("Azzera"), &dialog);
    const auto row = [&](QPushButton *pick, QPushButton *clear) {
        auto *widget = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(pick, 1);
        layout->addWidget(clear);
        return widget;
    };
    form->addRow(QStringLiteral("Prima curva:"), firstLabel);
    form->addRow(QString(), row(firstButton, firstClear));
    form->addRow(QStringLiteral("Seconda curva:"), secondLabel);
    form->addRow(QString(), row(secondButton, secondClear));
    SurfaceEndControls endControls(dialog, *form, viewport, replaced, definition);
    auto *loopBox = new QCheckBox(QStringLiteral("Bordo libero intero delle superfici"), &dialog);
    loopBox->setChecked(true);
    loopBox->setToolTip(QStringLiteral("Un clic su un bordo libero di una superficie sceglie (o toglie) tutto il suo loop"));
    form->addRow(QString(), loopBox);
    form->addRow(wrappedNote(QStringLiteral("Ogni curva e' una catena di tratti consecutivi (spigoli dei corpi, entita' degli schizzi, "
                                           "eliche), aperta o chiusa come l'altra. Le rette uniscono i punti alla stessa frazione di lunghezza."), &dialog));
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    form->addRow(status);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    CurvePicker picker;
    picker.viewport = viewport;
    picker.owner = replaced;
    picker.status = setStatus;
    picker.wholeLoop = loopBox;
    const auto refresh = [&] {
        firstLabel->setReferences(definition.ruledFirst);
        secondLabel->setReferences(definition.ruledSecond);
        firstButton->setChecked(picker.active == &definition.ruledFirst);
        secondButton->setChecked(picker.active == &definition.ruledSecond);
        viewport->setReferenceMarks(definition.ruledFirst + definition.ruledSecond + definition.loftStartFaces + definition.loftEndFaces);
        if (definition.ruledFirst.isEmpty() || definition.ruledSecond.isEmpty()) {
            scope->label->setText(QStringLiteral("scegli le due curve"));
            viewport->clearPreview();
            return;
        }
        if (picker.active) {
            scope->label->setText(QStringLiteral("termina la selezione per vedere l’anteprima"));
            viewport->clearPreview();
            return;
        }
        scope->request(definition);
    };
    picker.changed = refresh;
    endControls.changed = refresh;
    for (int k = 0; k < 2; ++k) {
        QVector<GeometryRef> *list = k == 0 ? &definition.ruledFirst : &definition.ruledSecond;
        QObject::connect(k == 0 ? firstButton : secondButton, &QPushButton::clicked, &dialog, [&, list] {
            endControls.stop();
            picker.install();
            if (picker.active == list) picker.stop();
            else picker.start(list);
            refresh();
        });
        QObject::connect(k == 0 ? firstClear : secondClear, &QPushButton::clicked, &dialog, [&, list] {
            list->clear();
            refresh();
        });
    }
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        if (definition.ruledFirst.isEmpty() || definition.ruledSecond.isEmpty())
            return QStringLiteral("Scegli le due curve.");
        return apply(definition);
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        picker.install();
        if (definition.ruledFirst.isEmpty() && replaced < 0) picker.start(&definition.ruledFirst);
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    scope.reset();
    return accepted;
}

static bool contourSurfaceDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                       const std::function<QString(const ExtrusionObject &)> &apply, bool patch) {
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = patch ? BodyFeature::BoundarySurface : BodyFeature::FillSurface;
    // Le superfici tra curve storiche non hanno supporti. Il valore
    // predefinito G1 di Riempimento non deve alterarne la costruzione.
    if (patch) {
        definition.ruledFirst.clear();
        definition.fillShapeFace = -1;
        if (definition.ruledSecond.isEmpty()) definition.fillContinuity = 0;
    }
    FunctionDialogPanel dialog(window);
    if (patch) dialog.setSizeIdentity(QStringLiteral("boundary"));
    else dialog.setSizeIdentity(QStringLiteral("fill"), {QStringLiteral("fillDialog")});
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setObjectName(patch ? QStringLiteral("boundaryDialog") : QStringLiteral("fillDialog"));
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    // Tre liste scelte nella vista: contorno, guide, facce adiacenti.
    struct ListRow {
        QWidget *label;
        QPushButton *pick;
        QPushButton *clear;
        QWidget *row;
    };
    const auto listRow = [&](const QString &pickText, const QString &listName = QString()) {
        QWidget *label;
        if (!listName.isEmpty()) label = new GeometryReferenceList(dialog, viewport, listName);
        else { auto *summary = new QLabel(&dialog); summary->setWordWrap(true); label = summary; }
        ListRow r{label, new QPushButton(pickText, &dialog), new QPushButton(QStringLiteral("Azzera"), &dialog), new QWidget(&dialog)};
        configurePickStep(r.pick);
        auto *layout = new QHBoxLayout(r.row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(r.pick, 1);
        layout->addWidget(r.clear);
        return r;
    };
    const ListRow boundaryRow = listRow(QStringLiteral("Scegli il contorno"), patch ? QStringLiteral("boundaryEdges") : QStringLiteral("fillBoundaryEdges")),
                  guideRow = listRow(QStringLiteral("Scegli le guide"), QStringLiteral("fillGuideEdges")),
                  faceRow = listRow(QStringLiteral("Scegli le facce"));
    auto *faceList = new QListWidget(&dialog);
    faceList->setObjectName(QStringLiteral("fillContactFaces"));
    faceList->setMinimumHeight(100);
    QVector<GeometryRef> previousFaces = definition.ruledSecond;
    QVector<double> previousInfluences;
    QVector<int> previousContinuities;for(int i=0;i<previousFaces.size();++i)previousContinuities.append(definition.fillFaceContinuities.value(i,-1));
    for (int i = 0; i < previousFaces.size(); ++i)
        previousInfluences.append(definition.fillFaceInfluences.value(i, definition.fillInfluence));
    faceRow.pick->setObjectName(QStringLiteral("fillPickFaces"));
    auto *detectButton = new QPushButton(QStringLiteral("Rileva"), &dialog);
    detectButton->setToolTip(QStringLiteral("Le facce dei corpi che hanno un bordo libero sul contorno"));
    faceRow.row->layout()->addWidget(detectButton);
    auto *loopBox = new QCheckBox(QStringLiteral("Bordo libero intero delle superfici"), &dialog);
    loopBox->setChecked(true);
    loopBox->setToolTip(QStringLiteral("Un clic su un bordo libero di una superficie sceglie (o toglie) tutto il suo loop"));
    auto *continuityBox = new QComboBox(&dialog);
    continuityBox->addItems({QStringLiteral("Contatto (G0)"), QStringLiteral("Tangenza (G1)"), QStringLiteral("Curvatura (G2)")});
    continuityBox->setObjectName(patch ? "boundaryContinuity" : "fillContinuity");
    continuityBox->setCurrentIndex(qBound(0, definition.fillContinuity, 2));
    continuityBox->setToolTip(QStringLiteral("Le frecce indicano la continuazione delle facce adiacenti. Azzurro per G1, ambra per G2."));
    auto *contactContinuity=new QComboBox(&dialog);contactContinuity->setObjectName("fillContactContinuity");contactContinuity->addItems({QStringLiteral("Eredita continuita comune"),QStringLiteral("Contatto G0"),QStringLiteral("Tangenza G1"),QStringLiteral("Curvatura G2")});
    auto *influenceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    influenceBox->setObjectName(QStringLiteral("fillFaceInfluence"));
    influenceBox->setLengthMeasurement(false);
    influenceBox->setDecimals(3);
    influenceBox->setRange(0.05, 20.0);
    influenceBox->setSingleStep(0.1);
    influenceBox->setValue(definition.fillInfluence);
    influenceBox->setKeyboardTracking(false);
    influenceBox->setToolTip(QStringLiteral("Regola la distribuzione della curvatura e la forma del raccordo (1: naturale), mantenendo il piano tangente sul bordo"));
    auto *weightBox = new ForgeCad::ExpressionSpinBox(&dialog);
    weightBox->setObjectName(QStringLiteral("fillGuideWeight"));
    weightBox->setLengthMeasurement(false);
    weightBox->setDecimals(3);
    weightBox->setRange(0.0, 100.0);
    weightBox->setSingleStep(0.1);
    weightBox->setValue(definition.fillGuideWeight);
    weightBox->setKeyboardTracking(false);
    weightBox->setToolTip(QStringLiteral("1: la superficie passa per le guide; meno di 1: le guide la attirano soltanto; 0: ignorate"));
    form->addRow(QStringLiteral("Contorno:"), boundaryRow.label);
    form->addRow(QString(), boundaryRow.row);
    form->addRow(QString(), loopBox);
    using Profile = ForgeCad::Kernel::BoundaryProfile;
    auto *edges = static_cast<GeometryReferenceList *>(boundaryRow.label);
    auto previousContour = definition.planarRefs;
    auto profiles = definition.boundaryProfiles;
    profiles.resize(previousContour.size());
    QComboBox *profileMode = nullptr, *profileDirection = nullptr;
    ForgeCad::ExpressionSpinBox *profileInfluence = nullptr;
    if (patch) {
        profileMode = new QComboBox(&dialog);
        profileMode->setObjectName("boundaryProfileContinuity");
        profileMode->addItems({QStringLiteral("Eredita dalla faccia"), QStringLiteral("Contatto G0"), QStringLiteral("Tangenza G1")});
        profileDirection = new QComboBox(&dialog);
        profileDirection->setObjectName("boundaryProfileDirection");
        profileDirection->addItems({QStringLiteral("Automatica"), QStringLiteral("Asse X"), QStringLiteral("Asse Y"), QStringLiteral("Asse Z")});
        profileDirection->setToolTip(QStringLiteral("Direzione trasversale. Automatica usa la faccia adiacente, la normale al piano della curva libera o la direzione interna per rette e curve sghembe."));
        profileInfluence = new ForgeCad::ExpressionSpinBox(&dialog);
        profileInfluence->setObjectName("boundaryProfileInfluence");
        profileInfluence->setLengthMeasurement(false);
        profileInfluence->setRange(.05, 20.);
        profileInfluence->setDecimals(3);
        profileInfluence->setSingleStep(.1);
        profileInfluence->setKeyboardTracking(false);
        profileInfluence->setToolTip(QStringLiteral("1 equivale al 100% della forza naturale di tangenza."));
        form->addRow(QStringLiteral("Curva selezionata:"), profileMode);
        form->addRow(QStringLiteral("Direzione G1:"), profileDirection);
        form->addRow(QStringLiteral("Influenza curva:"), profileInfluence);
        guideRow.label->hide();
        guideRow.row->hide();
        form->addRow(QStringLiteral("Continuità facce:"), continuityBox);
    } else {
        form->addRow(QStringLiteral("Guide:"), guideRow.label);
        form->addRow(QString(), guideRow.row);
    }
    form->addRow(QStringLiteral("Facce adiacenti:"), faceRow.label);
    form->addRow(QString(), faceRow.row);
    form->addRow(QString(), faceList);
    if (!patch) form->addRow(QStringLiteral("Continuità:"), continuityBox);
    form->addRow(QStringLiteral("Continuità faccia selezionata:"),contactContinuity);
    form->addRow(QStringLiteral("Influenza faccia selezionata:"), influenceBox);
    if (patch) weightBox->hide();
    else form->addRow(QStringLiteral("Peso delle guide:"), weightBox);
    auto *shapeBox = new QCheckBox(QStringLiteral("Usa la faccia selezionata per guidare la forma"), &dialog);
    shapeBox->setObjectName(QStringLiteral("fillShapeFace"));
    shapeBox->setToolTip(QStringLiteral("Guida la curvatura interna dalla faccia scelta, mantenendo i contatti con le altre facce."));
    auto *shapeWeightBox = new ForgeCad::ExpressionSpinBox(&dialog);
    shapeWeightBox->setLengthMeasurement(false);
    shapeWeightBox->setObjectName(QStringLiteral("fillShapeWeight"));shapeWeightBox->setRange(0,10);shapeWeightBox->setDecimals(3);
    shapeWeightBox->setValue(definition.fillShapeWeight);shapeWeightBox->setKeyboardTracking(false);
    if (patch) {
        shapeBox->hide();
        shapeWeightBox->hide();
        form->addRow(wrappedNote(QStringLiteral("Seleziona una curva del contorno per regolarne la G1 anche senza faccia. Il valore della curva prevale sulla faccia. "
            "G1 prosegue la tangenza e G2 anche la curvatura sui bordi delle facce adiacenti. "
            "Rileva le facce o sceglile nella vista. L’influenza 1 è quella naturale. Controlla gli scarti nell’esito."), &dialog));
    } else {
        form->addRow(shapeBox);
        form->addRow(QStringLiteral("Influenza sulla forma interna:"),shapeWeightBox);
        form->addRow(wrappedNote(QStringLiteral("Il contorno chiuso (in qualsiasi ordine) delimita la superficie, che passa per le curve guida "
                                           "interne. Dove il contorno sta sul bordo di una faccia adiacente la superficie la continua in "
                                           "tangenza o in curvatura; vicino a quei bordi le guide pesano meno, cosi' una guida che arriva "
                                           "con un'altra pendenza non crea una piega. In G1 la curvatura delle facce suggerisce la forma del "
                                           "raccordo; in G2 viene richiesta anche la continuita' di curvatura. L'influenza regola la forma."), &dialog));
    }
    form->addRow(wrappedNote(QStringLiteral("Per il raccordo automatico lascia vuoto il contorno e seleziona tre facce dello stesso corpo "
                                           "in G1 con influenza 1, senza guide. La nuova superficie lascia intatte le facce di partenza."), &dialog));
    auto *result = new FunctionMessage(&dialog);
    setFunctionMessageRole(result, FunctionMessageRole::Information);
    form->addRow(QStringLiteral("Esito:"), result);
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    form->addRow(status);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    CurvePicker picker;
    picker.viewport = viewport;
    picker.owner = replaced;
    picker.status = setStatus;
    picker.wholeLoop = loopBox;
    picker.faceList = &definition.ruledSecond;
    // Facce adiacenti proposte finche' non si scelgono a mano.
    bool autoFaces = (patch || replaced < 0) && definition.ruledSecond.isEmpty();
    const auto detect = [&] {
        definition.ruledSecond.clear();
        const int limit = replaced < 0 ? int(viewport->extrusions().size()) : replaced;
        std::vector<ForgeCad::Kernel::PathSegment> boundary;
        for (const GeometryRef &ref : definition.planarRefs) {
            std::vector<ForgeCad::Kernel::PathSegment> pieces;
            if (ForgeCad::geometryRefPath(ref, limit, viewport->sketches(), viewport->extrusions(), pieces, nullptr))
                boundary.insert(boundary.end(), pieces.begin(), pieces.end());
        }
        if (boundary.empty()) return;
        for (int b : viewport->resultBodiesBefore(limit)) {
            const ExtrusionObject &body = viewport->extrusions().at(b);
            if (!body.forgeBody) continue;
            for (const EdgePoint &point : ForgeCad::forgeFillContactFaces(boundary, *body.forgeBody)) {
                GeometryRef ref;
                ref.kind = 5;
                ref.index = b;
                ref.featureId = body.featureId;
                ref.point = point;
                definition.ruledSecond.append(ref);
            }
        }
    };
    const auto effective=[&](int row){const int own=definition.fillFaceContinuities.value(row,-1);return own<0?continuityBox->currentIndex():own;};
    const auto syncFaceControls = [&] {
        const QSignalBlocker block(influenceBox), shapeBlock(shapeBox),contactBlock(contactContinuity);
        const int row = faceList->currentRow();
        contactContinuity->setEnabled(row>=0);contactContinuity->setCurrentIndex(definition.fillFaceContinuities.value(row,-1)+1);
        shapeBox->setEnabled(effective(row)>0 && row>=0);
        shapeBox->setChecked(row>=0 && row==definition.fillShapeFace);
        shapeWeightBox->setEnabled(definition.fillShapeFace>=0 && effective(definition.fillShapeFace)>0);
        influenceBox->setEnabled(effective(row) > 0 && row >= 0 && row < definition.fillFaceInfluences.size());
        if (row >= 0 && row < definition.fillFaceInfluences.size()) influenceBox->setValue(definition.fillFaceInfluences[row]);
    };
    const auto syncProfile = [&] {
        const QSignalBlocker modeBlock(profileMode), directionBlock(profileDirection), strengthBlock(profileInfluence);
        const int row = edges->currentRow();
        const Profile p = profiles.value(row);
        profileMode->setEnabled(row >= 0);
        profileMode->setCurrentIndex(p.continuity + 1);
        profileDirection->setEnabled(p.continuity == 1);
        profileInfluence->setEnabled(p.continuity == 1);
        profileDirection->setCurrentIndex(p.direction);
        profileInfluence->setValue(p.influence);
    };
    const auto hasLocalG1 = [&] {
        return std::any_of(profiles.cbegin(), profiles.cend(), [](const Profile &p) { return p.continuity == 1; });
    };
    const auto refresh = [&] {
        // Rileva/picking possono riordinare o rimuovere facce: conserva il
        // valore per identita' topologica, mai per la vecchia riga dell'elenco.
        const int oldRow = faceList->currentRow();
        const GeometryRef selected = previousFaces.value(oldRow);
        const int oldShape=definition.fillShapeFace;
        const GeometryRef shapeRef=previousFaces.value(oldShape);
        int mappedShape=-1;
        QVector<double> values;QVector<int> continuities; int selectedRow = -1;
        for (int i = 0; i < definition.ruledSecond.size(); ++i) {
            const auto &ref = definition.ruledSecond[i]; double value = definition.fillInfluence;
            int continuity=-1;for (int j = 0; j < previousFaces.size(); ++j) if (picker.sameFace(ref, previousFaces[j])) { value = previousInfluences.value(j, definition.fillInfluence);continuity=previousContinuities.value(j,-1); break; }
            continuities.append(continuity);
            if (oldRow >= 0 && picker.sameFace(ref, selected)) selectedRow = i;
            if(oldShape>=0 && picker.sameFace(ref,shapeRef))mappedShape=i;
            values.append(value);
        }
        definition.fillShapeFace=mappedShape;
        definition.fillFaceContinuities=std::all_of(continuities.cbegin(),continuities.cend(),[](int c){return c<0;})?QVector<int>{}:continuities;
        if(definition.fillShapeFace>=0&&effective(definition.fillShapeFace)==0)definition.fillShapeFace=-1;
        definition.fillShapeWeight=shapeWeightBox->value();
        definition.fillFaceInfluences = values;
        previousFaces = definition.ruledSecond; previousInfluences = values;previousContinuities=continuities;
        {
            const QSignalBlocker block(faceList);
            faceList->clear();
            for (int i = 0; i < previousFaces.size(); ++i) {
                const auto &ref = previousFaces[i];
                faceList->addItem(QStringLiteral("%1 — F%2 / influenza %3")
                    .arg(ForgeCad::geometryRefText(ref, viewport->sketches(), viewport->extrusions())).arg(ref.point.subshape)
                    .arg(values[i], 0, 'g', 3) + QStringLiteral(" / G%1%2").arg(effective(i)).arg(continuities[i]<0?QStringLiteral(" (comune)"):QString()) + (i==definition.fillShapeFace ? QStringLiteral(" — guida della forma") : QString()));
            }
            faceList->setCurrentRow(selectedRow >= 0 ? selectedRow : faceList->count() ? 0 : -1);
        }
        edges->setReferences(definition.planarRefs);
        if (patch) {
            QVector<Profile> mapped;
            bool overridden = false;
            for (int i = 0; i < definition.planarRefs.size(); ++i) {
                Profile p;
                for (int j = 0; j < previousContour.size(); ++j)
                    if (GeometryReferenceList::sameReference(definition.planarRefs[i], previousContour[j])) {
                        p = profiles.value(j);
                        break;
                    }
                mapped.append(p);
                if (p.continuity < 0) continue;
                overridden = true;
                auto *item = edges->item(i);
                item->setText(item->text() + (p.continuity == 0 ? QStringLiteral(" — G0")
                    : QStringLiteral(" — G1 × %1").arg(p.influence, 0, 'g', 4)));
            }
            previousContour = definition.planarRefs;
            profiles = mapped;
            definition.boundaryProfiles = overridden ? profiles : QVector<Profile>{};
            if (edges->currentRow() < 0 && edges->count()) edges->setCurrentRow(0);
            syncProfile();
        }
        static_cast<GeometryReferenceList *>(guideRow.label)->setReferences(definition.ruledFirst);
        QStringList faceNames;
        for (const GeometryRef &ref : definition.ruledSecond) faceNames.append(ForgeCad::geometryRefText(ref, viewport->sketches(), viewport->extrusions()));
        static_cast<QLabel *>(faceRow.label)->setText(faceNames.isEmpty() ? (patch ? QStringLiteral("nessuna") : QStringLiteral("nessuna (solo contatto)")) : faceNames.join(QStringLiteral(", ")));
        boundaryRow.pick->setChecked(picker.active == &definition.planarRefs);
        guideRow.pick->setChecked(picker.active == &definition.ruledFirst);
        faceRow.pick->setChecked(picker.active == &definition.ruledSecond);
        viewport->setReferenceMarks(definition.planarRefs + definition.ruledFirst + definition.ruledSecond);
        definition.fillContinuity = continuityBox->currentIndex();

        definition.fillGuideWeight = weightBox->value();
        syncFaceControls();
        if (definition.planarRefs.isEmpty() && definition.ruledSecond.size() != 3) {
            scope->label->setText(QStringLiteral("scegli le curve del contorno"));
            result->clear();
            viewport->clearPreview();
            return;
        }
        if (picker.active) {
            scope->label->setText(QStringLiteral("termina la selezione per vedere l’anteprima"));
            result->clear();
            viewport->clearPreview();
            return;
        }
        if (patch && definition.fillContinuity > 0 && definition.ruledSecond.isEmpty() && !hasLocalG1()) {
            viewport->clearPreview();
            result->setText(QStringLiteral("Scegli la faccia adiacente sul bordo da raccordare."));
            return;
        }
        result->setText(QStringLiteral("in calcolo..."));
        scope->request(definition);
    };
    if (patch) {
        const auto updateProfile = [&] {
            const int row = edges->currentRow();
            if (row < 0 || row >= profiles.size()) return;
            const Profile previous = profiles[row];
            const Profile p{profileMode->currentIndex() - 1, profileInfluence->value(), profileDirection->currentIndex()};
            profiles[row] = p;
            if (autoFaces && p.continuity == 1 && p.direction == 0 &&
                (previous.continuity != 1 || previous.direction != 0) && definition.planarRefs[row].kind == 4) detect();
            refresh();
        };
        QObject::connect(edges, &QListWidget::currentRowChanged, &dialog, syncProfile);
        QObject::connect(profileMode, &QComboBox::currentIndexChanged, &dialog, updateProfile);
        QObject::connect(profileDirection, &QComboBox::currentIndexChanged, &dialog, updateProfile);
        QObject::connect(profileInfluence, &QDoubleSpinBox::valueChanged, &dialog, updateProfile);
        profileInfluence->onReturn = updateProfile;
    }
    picker.changed = [&] {
        if (picker.active == &definition.planarRefs && autoFaces && (!patch || continuityBox->currentIndex() > 0)) detect();
        refresh();
    };
    const auto toggle = [&](QVector<GeometryRef> *list) {
        if (picker.active == list) picker.stop();
        else {
            if (picker.active) picker.stop();
            picker.start(list);
        }
        refresh();
    };
    QObject::connect(boundaryRow.pick, &QPushButton::clicked, &dialog, [&] { toggle(&definition.planarRefs); });
    QObject::connect(guideRow.pick, &QPushButton::clicked, &dialog, [&] { toggle(&definition.ruledFirst); });
    QObject::connect(faceRow.pick, &QPushButton::clicked, &dialog, [&] {
        autoFaces = false;
        toggle(&definition.ruledSecond);
    });
    QObject::connect(boundaryRow.clear, &QPushButton::clicked, &dialog, [&] {
        definition.planarRefs.clear();
        if (autoFaces) definition.ruledSecond.clear();
        refresh();
    });
    QObject::connect(guideRow.clear, &QPushButton::clicked, &dialog, [&] {
        definition.ruledFirst.clear();
        refresh();
    });
    QObject::connect(faceRow.clear, &QPushButton::clicked, &dialog, [&] {
        autoFaces = false;
        definition.ruledSecond.clear();
        refresh();
    });
    QObject::connect(detectButton, &QPushButton::clicked, &dialog, [&] {
        autoFaces = true;
        detect();
        if (definition.ruledSecond.isEmpty()) setStatus(QStringLiteral("Nessuna faccia ha un bordo libero sul contorno."), false);
        refresh();
    });
    QObject::connect(continuityBox, &QComboBox::currentIndexChanged, &dialog, [&](int order) {
        if (patch && order > 0 && autoFaces) detect();
        refresh();
    });
    QObject::connect(contactContinuity,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,[&](int value){const int row=faceList->currentRow();if(row<0)return;if(previousContinuities.size()!=previousFaces.size())return;previousContinuities[row]=value-1;refresh();});
    const auto changeFaceInfluence = [&] {
        const int row = faceList->currentRow();
        if (row < 0 || row >= definition.fillFaceInfluences.size()) return;
        definition.fillFaceInfluences[row] = influenceBox->value();
        previousInfluences[row] = influenceBox->value();
        refresh();
    };
    QObject::connect(faceList, &QListWidget::currentRowChanged, &dialog, syncFaceControls);
    QObject::connect(influenceBox, &QDoubleSpinBox::valueChanged, &dialog, changeFaceInfluence);
    influenceBox->onReturn = changeFaceInfluence;
    QObject::connect(shapeBox,&QCheckBox::toggled,&dialog,[&](bool checked){
        if(checked)definition.fillShapeFace=faceList->currentRow();
        else if(definition.fillShapeFace==faceList->currentRow())definition.fillShapeFace=-1;
        refresh();
    });
    QObject::connect(shapeWeightBox,&QDoubleSpinBox::valueChanged,&dialog,refresh);
    shapeWeightBox->onReturn=refresh;
    weightBox->onReturn = refresh;
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        if (patch) profileInfluence->interpretText();
        influenceBox->interpretText();
        changeFaceInfluence();
        weightBox->interpretText();
        definition.fillContinuity = continuityBox->currentIndex();
        definition.fillGuideWeight = weightBox->value();
        if (patch && definition.fillContinuity > 0 && definition.ruledSecond.isEmpty() && !hasLocalG1())
            return QStringLiteral("Scegli la faccia adiacente sul bordo da raccordare.");
        if (definition.planarRefs.isEmpty() && definition.ruledSecond.size() != 3) return QStringLiteral("Scegli le curve del contorno.");
        return apply(definition);
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        FunctionMessage *previewLabel = scope->label;
        viewport->setPreviewCallback([previewLabel, result, viewport](const QString &error) {
            setFunctionPreviewResult(previewLabel, error);
            result->setText(error.isEmpty() ? viewport->previewNotice() : QString());
        });
        picker.install();
        if (definition.planarRefs.isEmpty() && definition.ruledSecond.isEmpty() && replaced < 0) picker.start(&definition.planarRefs);
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    scope.reset();
    return accepted;
}

bool boundaryDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                           const std::function<QString(const ExtrusionObject &)> &apply) {
    return contourSurfaceDialog(window, viewport, title, replaced, initial, apply, true);
}

bool fillDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                       const std::function<QString(const ExtrusionObject &)> &apply) {
    return contourSurfaceDialog(window, viewport, title, replaced, initial, apply, false);
}

bool planarDialog(QMainWindow *window, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                         const std::function<QString(const ExtrusionObject &)> &apply) {
    ExtrusionObject definition = initial;
    definition.operation = -1;
    definition.feature = BodyFeature::PlanarSurface;
    const QVector<SketchObject> &sketches = viewport->sketches();
    FunctionDialogPanel dialog(window);
    dialog.setSizeIdentity(QStringLiteral("planar"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    dialog.setModal(false);
    auto *form = dialog.createScrollableForm();
    auto *sourceBox = new QComboBox(&dialog);
    for (const SketchObject &sketch : sketches) sourceBox->addItem(QStringLiteral("Schizzo: %1").arg(sketch.name));
    sourceBox->addItem(QStringLiteral("Bordi scelti nella vista"));
    const int edgesItem = int(sketches.size());
    sourceBox->setCurrentIndex(!definition.planarRefs.isEmpty() || definition.sketchIndex < 0 || definition.sketchIndex >= sketches.size()
                                   ? edgesItem
                                   : definition.sketchIndex);
    auto *edgesLabel = new GeometryReferenceList(dialog, viewport, QStringLiteral("planarEdges"));
    auto *pickButton = new QPushButton(QStringLiteral("Scegli i bordi nella vista"), &dialog);
    pickButton->setObjectName(QStringLiteral("planarPickEdges"));
    configurePickStep(pickButton);
    auto *clearButton = new QPushButton(QStringLiteral("Azzera"), &dialog);
    auto *edgeRow = new QWidget(&dialog);
    auto *edgeLayout = new QHBoxLayout(edgeRow);
    edgeLayout->setContentsMargins(0, 0, 0, 0);
    edgeLayout->addWidget(pickButton, 1);
    edgeLayout->addWidget(clearButton);
    form->addRow(QStringLiteral("Sorgente:"), sourceBox);
    form->addRow(QStringLiteral("Bordi:"), edgesLabel);
    form->addRow(QString(), edgeRow);
    auto *loopBox = new QCheckBox(QStringLiteral("Bordo libero intero delle superfici"), &dialog);
    loopBox->setChecked(true);
    loopBox->setToolTip(QStringLiteral("Un clic su un bordo libero di una superficie sceglie (o toglie) tutto il suo loop"));
    form->addRow(QString(), loopBox);
    form->addRow(wrappedNote(QStringLiteral("I contorni chiusi complanari delimitano la superficie; quelli dentro un altro sono fori."), &dialog));
    auto *status = new FunctionMessage(&dialog);
    status->setMinimumWidth(280);
    form->addRow(status);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    std::unique_ptr<PreviewScope> scope;
    const auto setStatus = [status](const QString &text, bool error) {
        setFunctionMessageRole(status, error ? FunctionMessageRole::Error : FunctionMessageRole::Information);
        status->setText(text);
    };
    CurvePicker picker;
    picker.viewport = viewport;
    picker.owner = replaced;
    picker.status = setStatus;
    picker.wholeLoop = loopBox;
    const auto current = [&] {
        ExtrusionObject d = definition;
        if (sourceBox->currentIndex() == edgesItem) {
            d.sketchIndex = -1;
        } else {
            d.sketchIndex = sourceBox->currentIndex();
            d.planarRefs.clear();
        }
        return d;
    };
    const auto refresh = [&] {
        const bool edges = sourceBox->currentIndex() == edgesItem;
        for (QWidget *w : {static_cast<QWidget *>(edgesLabel), static_cast<QWidget *>(pickButton), static_cast<QWidget *>(clearButton), static_cast<QWidget *>(loopBox)}) w->setEnabled(edges);
        if (!edges && picker.active) picker.stop();
        edgesLabel->setReferences(definition.planarRefs);
        pickButton->setChecked(picker.active != nullptr);
        viewport->setReferenceMarks(edges ? definition.planarRefs : QVector<GeometryRef>());
        if (edges && definition.planarRefs.isEmpty()) {
            scope->label->setText(QStringLiteral("scegli i bordi"));
            viewport->clearPreview();
            return;
        }
        if (edges && picker.active) {
            scope->label->setText(QStringLiteral("termina la selezione per vedere l’anteprima"));
            viewport->clearPreview();
            return;
        }
        scope->request(current());
    };
    picker.changed = refresh;
    QObject::connect(sourceBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (sourceBox->currentIndex() == edgesItem && !picker.active)
            picker.start(&definition.planarRefs);
        refresh();
    });
    QObject::connect(pickButton, &QPushButton::clicked, &dialog, [&] {
        if (picker.active) picker.stop();
        else picker.start(&definition.planarRefs);
        refresh();
    });
    QObject::connect(clearButton, &QPushButton::clicked, &dialog, [&] {
        definition.planarRefs.clear();
        refresh();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto commit = [&]() -> QString {
        const ExtrusionObject d = current();
        if (d.sketchIndex < 0 && d.planarRefs.isEmpty()) return QStringLiteral("Scegli uno schizzo o i bordi.");
        return apply(d);
    };
    const bool accepted = runFunctionPanel(window, viewport, dialog, form, buttons, commit, [&] {
        scope = std::make_unique<PreviewScope>(viewport, dialog, form, replaced);
        picker.install();
        if (sourceBox->currentIndex() == edgesItem && replaced < 0) picker.start(&definition.planarRefs);
        refresh();
    });
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    scope.reset();
    return accepted;
}

bool sewDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, const ExtrusionObject &initial,
                      const std::function<QString(const ExtrusionObject &)> &apply) {
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    QVector<int> indices = viewport->resultBodiesBefore(replaced);  // solo i corpi esistenti, non gli stadi intermedi
    for (int operand : QVector<int>{initial.firstBody} + initial.booleanTools)
        if (operand >= 0 && operand < bodies.size() && (replaced < 0 || operand < replaced) && !indices.contains(operand)) indices.append(operand);
    std::sort(indices.begin(), indices.end());
    if (indices.isEmpty()) {
        QMessageBox::information(parent, title, QStringLiteral("Nella scena non ci sono superfici da cucire."));
        return false;
    }
    QVector<int> chosen;
    if (initial.firstBody >= 0) chosen = QVector<int>{initial.firstBody} + initial.booleanTools;
    if (chosen.isEmpty())
        for (const SceneSelection &selection : viewport->selectedObjects())
            if (selection.kind == SceneObjectKind::Extrusion && indices.contains(selection.index)) chosen.append(selection.index);
    if (chosen.size() < 2) {
        chosen.clear();
        for (int index : indices)
            if (bodies.at(index).visible && !bodies.at(index).solid) chosen.append(index);
    }
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("sew"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *list = new QListWidget(&dialog);
    list->setMinimumHeight(160);
    list->setObjectName(QStringLiteral("sewSurfaceList"));
    for (int index : indices) {
        const ExtrusionObject &body = bodies.at(index);
        const QString text = resultBodyLabel(viewport, index, false) + (body.solid ? QStringLiteral(" (solido: le sue facce)") : QString());
        auto *item = new QListWidgetItem(text, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(chosen.contains(index) ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, index);
    }
    auto *toleranceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    toleranceBox->setDecimals(8);
    toleranceBox->setRange(1e-8, 1.0);
    toleranceBox->setValue(initial.sewTolerance > 0.0 ? initial.sewTolerance : 1e-5);
    toleranceBox->setKeyboardTracking(false);
    toleranceBox->setToolTip(QStringLiteral("Distanza massima tra i bordi e i vertici da unire"));
    auto *solidBox = new QCheckBox(QStringLiteral("Crea un solido (le superfici devono chiudere un volume)"), &dialog);
    solidBox->setObjectName(QStringLiteral("sewSolid"));
    solidBox->setChecked(initial.sewSolid);
    BodyPicker picker(dialog, viewport, replaced, indices, nullptr, list);
    auto *surfaceRow = picker.row(list);
    auto *rowLayout = qobject_cast<QBoxLayout *>(surfaceRow->layout());
    auto *pickButton = surfaceRow->findChild<QPushButton *>();
    rowLayout->removeWidget(pickButton);
    auto *selectionButtons = new QVBoxLayout();
    selectionButtons->addWidget(pickButton);
    auto *selectAll = new QPushButton(QStringLiteral("Seleziona tutte"), &dialog);
    selectAll->setObjectName(QStringLiteral("sewSelectAll"));
    auto *clearAll = new QPushButton(QStringLiteral("Deseleziona tutte"), &dialog);
    clearAll->setObjectName(QStringLiteral("sewClearAll"));
    selectionButtons->addWidget(selectAll);
    selectionButtons->addWidget(clearAll);
    selectionButtons->addStretch();
    rowLayout->addLayout(selectionButtons);
    form->addRow(QStringLiteral("Superfici:"), surfaceRow);
    form->addRow(QStringLiteral("Tolleranza:"), toleranceBox);
    form->addRow(QString(), solidBox);
    form->addRow(wrappedNote(QStringLiteral("I bordi comuni (stessi estremi e stessa curva entro la tolleranza) si uniscono; un "
                                           "bordo su cui finisce il vertice di un'altra superficie si divide li'. Creando un solido, "
                                           "una singola superficie cilindrica puo' acquisire i trim dell'apertura che chiude."), &dialog));
    const PreviewScope scope(viewport, dialog, form, replaced);
    const auto current = [&] {
        ExtrusionObject body = initial;
        body.operation = -1;
        body.feature = BodyFeature::Sew;
        QVector<int> inputs;
        for (int row = 0; row < list->count(); ++row)
            if (list->item(row)->checkState() == Qt::Checked) inputs.append(list->item(row)->data(Qt::UserRole).toInt());
        body.firstBody = inputs.value(0, -1);
        body.booleanTools = inputs.mid(1);
        body.sewTolerance = toleranceBox->value();
        body.sewSolid = solidBox->isChecked();
        return body;
    };
    const auto refresh = [&] {
        const ExtrusionObject body = current();
        if (body.firstBody < 0) {
            scope.label->setText(QStringLiteral("spunta le superfici da cucire"));
            viewport->clearPreview();
            return;
        }
        scope.request(body);
    };
    const auto setAll = [&](Qt::CheckState state) {
        picker.stop();
        {
            const QSignalBlocker blocker(list);
            for (int row = 0; row < list->count(); ++row) list->item(row)->setCheckState(state);
        }
        refresh();
    };
    QObject::connect(selectAll, &QPushButton::clicked, &dialog, [&] { setAll(Qt::Checked); });
    QObject::connect(clearAll, &QPushButton::clicked, &dialog, [&] { setAll(Qt::Unchecked); });
    picker.changed = refresh;
    picker.message = [&](const QString &text, bool) { scope.label->setText(text); };
    picker.install();
    QObject::connect(list, &QListWidget::itemChanged, &dialog, [&] {
        if (!picker.handling()) refresh();
    });
    QObject::connect(toleranceBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(solidBox, &QCheckBox::toggled, &dialog, refresh);
    refresh();
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const auto run = [&] {
        picker.stop();
        const ExtrusionObject body = current();
        if (body.firstBody < 0) return QStringLiteral("Spunta le superfici da cucire.");
        return apply(body);
    };
    return runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, run);
}

QVector<EdgePoint> completeExtensionContours(const ForgeCad::ForgeBody &body, const QVector<EdgePoint> &edges) {
    if (!body) return {};
    ForgeCad::Kernel::Box box;
    for (auto vertex : body->vertices()) box.add(body->vertex(vertex).point);
    const double reach = 1e-3 * std::max(1.0, box.diagonal());
    QVector<EdgePoint> result;
    QSet<int> included;
    for (const auto &reference : edges) {
        const auto edge = ForgeCad::resolveEdgeReference(*body, reference, reach);
        if (!edge.valid()) return {};
        const auto loop = ForgeCad::freeBoundaryLoop(*body, edge);
        if (loop.isEmpty()) return {};
        for (const auto &part : loop) {
            if (included.contains(part.subshape)) continue;
            included.insert(part.subshape);
            result.append(part);
        }
    }
    return result;
}

ExtendDialogResult extendDialog(QWidget *parent, CadViewport *viewport, const QString &title, int base, int hidden, const QVector<EdgePoint> &edges,
                               double distance, bool linear, bool pickInView, const std::function<QString(int, const QVector<EdgePoint> &, double, bool)> &apply) {
    ExtendDialogResult result;
    int selectedBase = base;
    QVector<EdgePoint> picked = edges, complete;
    bool previewStarted = !pickInView;
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(QStringLiteral("surface-extend"));
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *distanceBox = new ForgeCad::ExpressionSpinBox(&dialog);
    distanceBox->setObjectName(QStringLiteral("extendDistance"));
    distanceBox->setDecimals(6);
    distanceBox->setRange(0.000001, 100000.0);
    distanceBox->setKeyboardTracking(false);
    distanceBox->setValue(distance);
    auto *typeBox = new QComboBox(&dialog);
    typeBox->setObjectName(QStringLiteral("extendType"));
    typeBox->addItems({QStringLiteral("Stessa superficie (prolungata)"), QStringLiteral("Lineare (tangente)")});
    typeBox->setCurrentIndex(linear ? 1 : 0);
    typeBox->setToolTip(QStringLiteral("Stessa superficie: la superficie prosegue oltre il bordo (piani, cilindri, superfici estruse con la curva prolungata).\n"
                                       "Lineare: una striscia tangente alla superficie lungo il bordo."));
    form->addRow(QStringLiteral("Distanza lungo la superficie:"), distanceBox);
    form->addRow(QStringLiteral("Tipo:"), typeBox);
    auto *completeBox = new QCheckBox(QStringLiteral("Estendi i contorni completi"), &dialog);
    completeBox->setObjectName(QStringLiteral("extendCompleteContours"));
    completeBox->setToolTip(QStringLiteral("Include tutti i bordi collegati ai bordi scelti, anche quelli delle facce molto sottili."));
    form->addRow(QString(), completeBox);
    auto *edgeCount = new GeometryReferenceList(dialog, viewport, QStringLiteral("extendEdges"));
    edgeCount->setToolTip(QStringLiteral("Clicca i bordi nella vista per aggiungerli o rimuoverli. Seleziona una voce per evidenziarla."));
    form->addRow(QStringLiteral("Bordi:"), edgeCount);
    if (pickInView) form->addRow(wrappedNote(QStringLiteral("Seleziona nella vista i bordi da estendere, poi imposta distanza e tipo e premi Conferma. Un altro clic su un bordo lo rimuove."), &dialog));
    const auto selectedEdges = [&] { return completeBox->isChecked() ? complete : picked; };
    auto *previewLabel = new FunctionMessage(&dialog);
    previewLabel->setObjectName(QStringLiteral("functionPreviewMessage"));
    form->addRow(QStringLiteral("Anteprima:"), previewLabel);
    addPreviewInspection(viewport, dialog, form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const auto refresh = [&] {
        complete = completeExtensionContours(viewport->extrusions().value(selectedBase).forgeBody, picked);
        {
            const QSignalBlocker blocker(completeBox);
            completeBox->setEnabled(!complete.isEmpty());
            if (complete.isEmpty()) completeBox->setChecked(false);
        }
        const auto selected = selectedEdges();
        edgeCount->setEdges(selectedBase, selected);
        if (!previewStarted || selectedBase < 0 || selected.isEmpty()) {
            viewport->clearPreview();
            previewLabel->setText(QStringLiteral("seleziona almeno un bordo nella vista"));
            return;
        }
        previewLabel->setText(QStringLiteral("in calcolo..."));
        viewport->requestExtendPreview(selectedBase, selected, distanceBox->value(), typeBox->currentIndex() == 1, hidden);
    };
    viewport->setPreviewCallback([previewLabel](const QString &error) {
        setFunctionPreviewResult(previewLabel, error);
    });
    QObject::connect(distanceBox, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(typeBox, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(completeBox, &QCheckBox::toggled, &dialog, refresh);
    if (pickInView) {
        dialog.setActiveStep(edgeCount, QStringLiteral("Bordi"));
        viewport->setEdgePickPanelKeyCallbacks(
            [buttons] { buttons->button(QDialogButtonBox::Ok)->click(); },
            [&dialog] { dialog.reject(); });
        viewport->setEdgePickChangedCallback([&](int body, QVector<EdgePoint> changed) {
            selectedBase = body;
            picked = std::move(changed);
            refresh();
        });
        QTimer::singleShot(0, &dialog, [&] {
            previewStarted = true;
            refresh();
        });
    }
    refresh();
    distanceBox->selectAll();
    const auto commit = [&] {
        const auto selected = selectedEdges();
        if (selectedBase < 0 || selected.isEmpty()) return QStringLiteral("Seleziona almeno un bordo nella vista.");
        return apply(selectedBase, selected, distanceBox->value(), typeBox->currentIndex() == 1);
    };
    result.applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, commit);
    result.edges = selectedEdges();
    if (pickInView) {
        viewport->setEdgePickPanelKeyCallbacks({}, {});
        viewport->setEdgePickChangedCallback({});
        viewport->endEdgePick(true);
    }
    viewport->setPreviewCallback({});
    viewport->closeFunctionPreview();
    result.distance = distanceBox->value();
    result.linear = typeBox->currentIndex() == 1;
    return result;
}

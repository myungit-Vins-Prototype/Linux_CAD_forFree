#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_gui_common.h"
#include "cad_expression.h"
#include "cad_datum.h"
#include "cad_forge.h"
#include "fk_precision.h"
#include <algorithm>
#include <array>
#include <limits>
#include <QScrollArea>
#include <QTreeWidget>

using ForgeCad::Gui::wrappedNote;
using ForgeCad::Gui::runUntilApplied;

bool trimDialog(QWidget *parent, CadViewport *viewport, const QString &title, int replaced, ExtrusionObject definition,
                       const std::function<QString(const ExtrusionObject &)> &apply) {
    // Superfici e strumento: i corpi che esistono in quel punto della storia, non le feature.
    const QVector<int> savedBodies = QVector<int>{definition.firstBody, definition.secondBody} + definition.booleanTools;
    const bool split = definition.trimKeepAll;
    const QVector<int> sheets = operandBodies(viewport, replaced, savedBodies, [split](const ExtrusionObject &body) {
        return !split || (body.forgeBody && body.forgeBody->isSheet());
    });
    QVector<int> tools = operandBodies(viewport, replaced, savedBodies, [](const ExtrusionObject &) { return true; });
    const int historyEnd = replaced >= 0 ? replaced : viewport->historyPosition();
    for (int index = 0; index < historyEnd; ++index)
        if (viewport->extrusions().at(index).feature == BodyFeature::DatumPlane
            && viewport->extrusions().at(index).datumValid && !tools.contains(index)) tools.append(index);
    if (sheets.isEmpty()) {
        QMessageBox::information(parent, title, split ? QStringLiteral("Serve una superficie da dividere.")
                                                      : QStringLiteral("Serve un corpo o una superficie da tagliare."));
        return false;
    }
    const auto label = [&](int index) { return resultBodyLabel(viewport, index); };
    FunctionDialogPanel dialog(parent);
    dialog.setSizeIdentity(split ? QStringLiteral("splitSurface") : QStringLiteral("trim"));
    dialog.setObjectName(split ? QStringLiteral("splitSurfaceDialog") : QStringLiteral("trimDialog"));
    if (split) dialog.setMinimumHeight(350);
    else {
        // Anche una dimensione salvata dal pannello a un solo corpo deve
        // lasciare visibili elenco e strumento. Il dock limita alla vista.
        dialog.setMinimumSize(394, 750);
        dialog.setProperty("functionPanelPreferredWidth", 414);
    }
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *modeBox = new QComboBox(&dialog);
    modeBox->setObjectName(QStringLiteral("trimMode"));
    modeBox->addItems({QStringLiteral("Uno strumento, più superfici"), QStringLiteral("Tra due superfici (solidi)"),
                       QStringLiteral("Più strumenti, una superficie")});
    modeBox->setCurrentIndex(!definition.trimSharedTool && !definition.trimRegions.isEmpty() ? 2 :
                             definition.feature == BodyFeature::SurfaceTools && definition.surfaceTool.mode == 5 ? 1 : 0);
    modeBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    form->addRow(QStringLiteral("Tipo di taglio:"), modeBox);
    form->setRowVisible(modeBox, !split);
    const auto betweenSurfaces = [&] { return !split && modeBox->currentIndex() == 1; };
    const auto multipleSurfaces = [&] { return !split && modeBox->currentIndex() == 2; };
    const auto shared = [&] { return !split && modeBox->currentIndex() == 0; };
    auto *sheetBox = new QComboBox(&dialog), *toolBox = new QComboBox(&dialog);
    auto *bothBox = new QCheckBox(&dialog);
    sheetBox->setObjectName(QStringLiteral("trimSource"));
    toolBox->setObjectName(QStringLiteral("trimTool"));
    bothBox->setObjectName(QStringLiteral("trimBoth"));
    bothBox->setChecked(definition.trimBoth);
    for (int index : sheets) sheetBox->addItem(label(index));
    for (int index : tools) toolBox->addItem(label(index));
    const int sketchStart = int(tools.size());
    const auto sketches = viewport->sketchesBefore(replaced);
    for (int i = 0; i < viewport->sketches().size(); ++i)
        if (sketches.contains(i)) toolBox->addItem(QStringLiteral("Schizzo: ") + viewport->sketches().at(i).name, i);
    const int planeStart = toolBox->count();
    for (const QString &plane : planeNames()) toolBox->addItem(plane);
    sheetBox->setPlaceholderText(split ? QStringLiteral("Scegli una superficie") : QStringLiteral("Scegli un corpo"));
    toolBox->setPlaceholderText(QStringLiteral("Scegli uno strumento"));
    for (auto *box : {toolBox, sheetBox}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(12);
        box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    toolBox->setCurrentIndex(-1);
    const int savedSheet = int(sheets.indexOf(definition.firstBody));
    sheetBox->setCurrentIndex(replaced >= 0 ? savedSheet : qMax(0, savedSheet));
    if (definition.secondBody >= 0 && (replaced >= 0 || tools.contains(definition.secondBody)))
        toolBox->setCurrentIndex(int(tools.indexOf(definition.secondBody)));
    else if (definition.sketchIndex >= 0 && definition.sketchIndex < viewport->sketches().size())
        toolBox->setCurrentIndex(toolBox->findData(definition.sketchIndex));
    else if (definition.secondBody < 0 && definition.firstBody >= 0 && replaced >= 0 && definition.feature == BodyFeature::SheetTrim)
        toolBox->setCurrentIndex(planeStart + qBound(0, definition.trimPlane, 2));
    BodyPicker sheetPicker(dialog, viewport, replaced, sheets, sheetBox), toolPicker(dialog, viewport, replaced, tools, toolBox);
    toolPicker.acceptSketches(sketchStart);
    sheetPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    toolPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    auto *sheetRow = sheetPicker.row(sheetBox);
    form->addRow(split ? QStringLiteral("Superficie da dividere:") : QStringLiteral("Corpo da tagliare:"), sheetRow);
    auto *targets = new QListWidget(&dialog);
    targets->setObjectName(QStringLiteral("trimTargets"));
    targets->setMinimumHeight(96);
    targets->setMaximumHeight(114);
    QVector<int> surfaceTools;
    auto *multiTools = new QListWidget(&dialog);
    multiTools->setObjectName(QStringLiteral("trimMultipleTools"));
    multiTools->setMaximumHeight(144);
    for (int index : sheets) {
        if (split || !viewport->extrusions().at(index).forgeBody) continue;
        surfaceTools.append(index);
        auto *target = new QListWidgetItem(resultBodyLabel(viewport, index, false), targets);
        target->setData(Qt::UserRole, index);
        target->setCheckState(index == definition.firstBody || (definition.trimSharedTool && definition.booleanTools.contains(index))
                              ? Qt::Checked : Qt::Unchecked);
        auto *item = new QListWidgetItem(label(index), multiTools);
        item->setData(Qt::UserRole, index);
        item->setCheckState(!definition.trimSharedTool && index != definition.firstBody && savedBodies.contains(index) ? Qt::Checked : Qt::Unchecked);
    }
    BodyPicker targetPicker(dialog, viewport, replaced, surfaceTools, nullptr, targets);
    targetPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    auto *targetRow = targetPicker.row(targets);
    auto *targetLayout = static_cast<QBoxLayout *>(targetRow->layout());
    auto *pickTargets = targetRow->findChild<QPushButton *>();
    pickTargets->setObjectName(QStringLiteral("trimPickTargets"));
    pickTargets->setAccessibleName(QStringLiteral("Superfici da tagliare"));
    targetLayout->removeWidget(pickTargets);
    auto *targetActions = new QVBoxLayout();
    auto *selectAll = new QPushButton(QStringLiteral("Tutte"), &dialog);
    auto *clearAll = new QPushButton(QStringLiteral("Nessuna"), &dialog);
    selectAll->setObjectName(QStringLiteral("trimSelectAll"));
    clearAll->setObjectName(QStringLiteral("trimClearAll"));
    targetActions->addWidget(pickTargets);
    targetActions->addWidget(selectAll);
    targetActions->addWidget(clearAll);
    targetActions->addStretch();
    targetRow->setFixedHeight(qMax(96, targetActions->minimumSize().height()));
    targetLayout->setAlignment(targets, Qt::AlignTop);
    targetLayout->addLayout(targetActions);
    auto *targetLabel = new QLabel(QStringLiteral("Superfici da tagliare"), &dialog);
    targetLabel->setBuddy(targets);
    targetLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    form->addRow(targetLabel);
    form->addRow(targetRow);
    auto *toolRow = toolPicker.row(toolBox);
    toolRow->findChild<QPushButton *>()->setObjectName(QStringLiteral("trimPickTool"));
    toolBox->setToolTip(QStringLiteral("Scegli un corpo, una superficie, un piano o uno schizzo."));
    toolRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    form->addRow(QStringLiteral("Strumento:"), toolRow);
    BodyPicker multiPicker(dialog, viewport, replaced, surfaceTools, nullptr, multiTools);
    multiPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    auto *multiRow = multiPicker.row(multiTools);
    form->addRow(QStringLiteral("Superfici di taglio:"), multiRow);
    bothBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    form->addRow(bothBox);
    std::array<GeometryRef, 2> limits;
    if (betweenSurfaces())
        for (int i = 0; i < qMin(2, int(definition.surfaceTool.targets.size())); ++i) limits[i] = definition.surfaceTool.targets[i];
    std::array<GeometryReferenceList *, 2> limitLists;
    std::array<QPushButton *, 2> limitPicks, limitRemoves;
    std::array<QCheckBox *, 2> reverse;
    QVector<QWidget *> limitRows;
    int choosingLimit = -1;
    for (int i = 0; i < 2; ++i) {
        limitLists[i] = new GeometryReferenceList(dialog, viewport, QStringLiteral("solidTrimLimit%1").arg(i));
        limitLists[i]->setMaximumHeight(52);
        limitPicks[i] = new QPushButton(QStringLiteral("Scegli faccia"), &dialog);
        limitPicks[i]->setObjectName(QStringLiteral("solidTrimPick%1").arg(i));
        limitRemoves[i] = new QPushButton(QStringLiteral("Rimuovi"), &dialog);
        limitRemoves[i]->setObjectName(QStringLiteral("solidTrimRemove%1").arg(i));
        auto *controls = new QWidget(&dialog);
        auto *row = new QHBoxLayout(controls);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(limitPicks[i]);
        row->addWidget(limitRemoves[i]);
        reverse[i] = new QCheckBox(QStringLiteral("Inverti lato da conservare"), &dialog);
        reverse[i]->setObjectName(QStringLiteral("solidTrimReverse%1").arg(i));
        reverse[i]->setChecked(i ? definition.surfaceTool.trimReverseSecond : definition.surfaceTool.trimReverseFirst);
        form->addRow(i ? QStringLiteral("Seconda superficie:") : QStringLiteral("Prima superficie:"), limitLists[i]);
        form->addRow(controls);
        form->addRow(reverse[i]);
        limitRows << limitLists[i] << controls << reverse[i];
    }
    auto *limitNote = wrappedNote(QStringLiteral("Conserva tutti i solidi compresi tra le due facce e chiude i tagli sulle superfici originali. "
        "Scegli le facce nella vista o nella storyboard. Le facce devono attraversare completamente i solidi: estendile prima se necessario."), &dialog);
    form->addRow(limitNote);
    limitRows << limitNote;
    // Strumento schizzo: proiezione sulla prima faccia incontrata (di default
    // nelle funzioni nuove) o taglio passante lungo la normale (file precedenti).
    auto *methodBox = new QComboBox(&dialog);
    methodBox->setObjectName(QStringLiteral("trimSketchMethod"));
    methodBox->addItems({QStringLiteral("Proiezione sulla prima faccia incontrata"), QStringLiteral("Taglio passante lungo la normale (tutte le facce)")});
    methodBox->setCurrentIndex(definition.trimProject || replaced < 0 ? 0 : 1);
    auto *projectModeBox = new QComboBox(&dialog);
    projectModeBox->addItems({QStringLiteral("Togli le parti dentro il profilo"), QStringLiteral("Tieni solo le parti dentro il profilo"),
                              QStringLiteral("Dividi soltanto le facce (linea di divisione)")});
    projectModeBox->setCurrentIndex(qBound(0, definition.projectionMode, 2));
    auto *projectReverse = new QCheckBox(QStringLiteral("Inverti il verso della proiezione"), &dialog);
    projectReverse->setObjectName(QStringLiteral("trimProjectReverse"));
    projectReverse->setChecked(definition.projectionReverse);
    auto *projectNote = wrappedNote(QStringLiteral("Lo schizzo (senza le entita' di costruzione) va lungo la normale del suo piano, di default verso il corpo, "
                                                   "sulla prima faccia che incontra: le facce sotto restano intere. I tratti che ricalcano bordi "
                                                   "esistenti (anche la corda di un bordo curvo corto, entro 0,001 mm) delimitano la regione senza nuovi tagli."), &dialog);
    auto *projectResult = new FunctionMessage(&dialog);
    setFunctionMessageRole(projectResult, FunctionMessageRole::Information);
    form->addRow(QStringLiteral("Metodo dello schizzo:"), methodBox);
    form->addRow(QStringLiteral("Taglio:"), projectModeBox);
    form->setRowVisible(projectModeBox, !split);
    form->addRow(QString(), projectReverse);
    form->addRow(projectNote);
    form->addRow(QStringLiteral("Esito:"), projectResult);
    auto *selectionMode = new QComboBox(&dialog);
    selectionMode->setObjectName(QStringLiteral("trimSelectionMode"));
    selectionMode->addItems({QStringLiteral("Conserva le parti selezionate"), QStringLiteral("Elimina le parti selezionate")});
    selectionMode->setCurrentIndex(definition.trimRemove ? 1 : 0);
    selectionMode->setToolTip(QStringLiteral("Cambiando modalità le spunte restano sulle stesse parti e si inverte il risultato."));
    form->addRow(QStringLiteral("Selezione:"), selectionMode);
    const auto removing = [&] { return selectionMode->currentIndex() == 1; };
    auto *focusBox = new QComboBox(&dialog);
    focusBox->setObjectName(QStringLiteral("trimRegionFocus"));
    focusBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    focusBox->setMinimumContentsLength(14);
    selectionMode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    focusBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    form->addRow(QStringLiteral("Mostra:"), focusBox);
    auto *regionTree = new QTreeWidget(&dialog);
    regionTree->setObjectName(QStringLiteral("trimRegions"));
    regionTree->setHeaderHidden(true);
    regionTree->setMinimumHeight(144);
    regionTree->setMaximumHeight(194);
    regionTree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    regionTree->setToolTip(QStringLiteral("Spunta le parti oppure cliccale nella vista. Usa Mostra per isolare una superficie."));
    form->addRow(regionTree);
    // Lo spazio libero resta sotto i controlli durante la scelta dalla vista.
    auto *space = new QWidget(&dialog);
    space->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    form->addRow(space);
    addPreviewInspection(viewport, dialog, form);
    const PreviewScope scope(viewport, dialog, form, replaced);
    if (replaced >= 0) viewport->setPanelEditContext(replaced, sketches);
    {
        FunctionMessage *previewLabel = scope.label;
        viewport->setPreviewCallback([previewLabel, projectResult, viewport](const QString &error) {
            setFunctionPreviewResult(previewLabel, error);
            projectResult->setText(error.isEmpty() ? viewport->previewNotice() : QString());
        });
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->setObjectName(QStringLiteral("trimButtons"));
    auto *ok = buttons->button(QDialogButtonBox::Ok);
    auto *finishToolPick = buttons->addButton(QStringLiteral("Mostra suddivisione"), QDialogButtonBox::ActionRole);
    finishToolPick->setObjectName(QStringLiteral("trimFinishToolPick"));
    bool initialSelectionPending = replaced < 0 && !sheets.contains(definition.firstBody);
    QVector<int> multiBodies;
    QVector<QVector<SheetPiece>> multiPieces;
    bool multiReciprocal = false;
    QString multiError, sharedKey;
    const auto selectedBodies = [&] {
        QVector<int> result, checked;
        if (!shared()) {
            const int source = sheets.value(sheetBox->currentIndex(), -1);
            if (source < 0) return result;
            result.append(source);
            if (!multipleSurfaces()) return result;
        }
        auto *list = shared() ? targets : multiTools;
        for (int i = 0; i < list->count(); ++i) {
            const auto *item = list->item(i);
            const int index = item->data(Qt::UserRole).toInt();
            if (item->checkState() == Qt::Checked && !result.contains(index)) checked.append(index);
        }
        for (int index : savedBodies) if (checked.removeOne(index)) result.append(index);
        return result + checked;
    };
    const auto regionBodies = [&] {
        auto bodies = selectedBodies();
        if (shared() && bothBox->isChecked()) bodies.append(tools.value(toolBox->currentIndex(), -1));
        return bodies;
    };
    const auto chosenRegions = [&] {
        QVector<QVector<SpatialPoint>> result(multiBodies.size());
        for (int i = 0; i < regionTree->topLevelItemCount(); ++i) {
            const auto *group = regionTree->topLevelItem(i);
            for (int j = 0; j < group->childCount(); ++j) {
                if (group->child(j)->checkState(0) != Qt::Checked) continue;
                const EdgePoint &p = multiPieces.at(i).at(j).point;
                result[i].append({p.x, p.y, p.z});
            }
        }
        return result;
    };
    const auto current = [&] {
        ExtrusionObject d = definition;
        d.operation = -1;
        d.feature = BodyFeature::SheetTrim;
        d.firstBody = selectedBodies().value(0, -1);
        // Only the active mode contributes operands to regeneration and persistence.
        d.surfaceTool = {};
        d.trimSharedTool = false;
        d.trimRemove = !split && !betweenSurfaces() && removing();
        d.trimRegions.clear();
        d.booleanTools.clear();
        if (multipleSurfaces()) {
            const auto bodies = selectedBodies();
            d.secondBody = bodies.value(1, -1);
            d.booleanTools = bodies.mid(2);
            d.sketchIndex = -1;
            d.trimPlane = 0;
            d.trimProject = false;
            d.trimBoth = bothBox->isChecked();
            d.trimKeep = {};
            d.trimToolKeep = {};
            d.trimRegions = bodies == multiBodies ? chosenRegions() : QVector<QVector<SpatialPoint>>(bodies.size());
            return d;
        }
        if (betweenSurfaces()) {
            d.feature = BodyFeature::SurfaceTools;
            d.surfaceTool.mode = 5;
            for (const auto &ref : limits) if (ref.kind == 5) d.surfaceTool.targets.append(ref);
            d.surfaceTool.trimReverseFirst = reverse[0]->isChecked();
            d.surfaceTool.trimReverseSecond = reverse[1]->isChecked();
            d.secondBody = d.sketchIndex = -1;
            d.trimPlane = 0;
            d.trimBoth = d.trimProject = false;
            return d;
        }
        const int tool = toolBox->currentIndex();
        d.secondBody = tool >= 0 && tool < tools.size() ? tools.at(tool) : -1;
        d.sketchIndex = tool >= sketchStart && tool < planeStart ? toolBox->currentData().toInt() : -1;
        d.trimPlane = tool >= planeStart ? tool - planeStart : 0;
        d.trimBoth = !split && bothBox->isChecked() && d.secondBody >= 0 && viewport->extrusions().at(d.secondBody).forgeBody;
        d.trimProject = d.sketchIndex >= 0 && methodBox->currentIndex() == 0;
        if (d.trimProject) d.trimRemove = false;
        d.projectionMode = split ? 2 : projectModeBox->currentIndex();
        d.projectionReverse = projectReverse->isChecked();
        if (split) {
            d.trimKeep = {};
            d.trimToolKeep = {};
            return d;
        }
        d.booleanTools = selectedBodies().mid(1);
        d.trimSharedTool = d.trimBoth || !d.booleanTools.isEmpty();
        d.trimKeep = {};
        d.trimToolKeep = {};
        if (!d.trimProject && regionBodies() == multiBodies) {
            auto groups = chosenRegions();
            if (!d.trimRemove && !d.trimBoth && groups.size() == 1 && groups.front().size() == 1) {
                const auto &p = groups.front().front();
                d.trimKeep = {p.x, p.y, p.z};
            } else {
                d.trimSharedTool = true;
                d.trimRegions = std::move(groups);
            }
        }
        return d;
    };
    const auto retained = [&](bool selected) { return selected != removing(); };
    const auto updateRegionView = [&] {
        QVector<QVector<int>> kept(regionTree->topLevelItemCount());
        for (int i = 0; i < kept.size(); ++i) {
            const auto *group = regionTree->topLevelItem(i);
            for (int j = 0; j < group->childCount(); ++j)
                if (retained(group->child(j)->checkState(0) == Qt::Checked)) kept[i].append(j);
        }
        viewport->setTrimPartView(focusBox->currentData().isValid() ? focusBox->currentData().toInt() : -1, kept);
    };
    const auto setRegionBodies = [&](const QVector<int> &bodies) {
        const QVariant previous = focusBox->currentData();
        const QSignalBlocker blocker(focusBox);
        focusBox->clear();
        focusBox->addItem(QStringLiteral("Tutti i corpi"), -1);
        for (int body : bodies) focusBox->addItem(label(body), body);
        focusBox->setCurrentIndex(qMax(0, focusBox->findData(previous)));
        form->setRowVisible(focusBox, bodies.size() > 1);
        updateRegionView();
    };
    const auto sewRegions = [&](const QVector<ForgeCad::ForgeBody> &regions, QString &error) {
        const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
        return ForgeCad::forgeSew(regions, ForgeCad::Kernel::scaledAccuracy(1e-6), false, &error);
    };
    const auto publishRegionPreview = [&](const ExtrusionObject &d, const ForgeCad::ForgeBody &geometry,
                                          const BodyDisplay &display, const QString &error = {}) {
        ok->setEnabled(bool(geometry));
        viewport->showTrimPreview(d, geometry, display, replaced, error);
    };
    const auto pickingOperands = [&] {
        return sheetPicker.active() || toolPicker.active() || multiPicker.active() || targetPicker.active();
    };
    // Valida le spunte anche alla conferma da tastiera, prima di riusare l’anteprima.
    const auto regionSelectionError = [&]() -> QString {
        int selected = 0, total = 0;
        for (int i = 0; i < regionTree->topLevelItemCount(); ++i) {
            const auto *group = regionTree->topLevelItem(i);
            int count = 0;
            for (int j = 0; j < group->childCount(); ++j)
                if (group->child(j)->checkState(0) == Qt::Checked) ++count;
            if (shared() && !multiReciprocal && count == 0)
                return (removing() ? QStringLiteral("Scegli almeno una parte di %1 da eliminare.")
                                   : QStringLiteral("Scegli almeno una parte di %1 da conservare.")).arg(label(multiBodies[i]));
            if (shared() && !multiReciprocal && removing() && count == group->childCount())
                return QStringLiteral("Deve rimanere almeno una parte di %1.").arg(label(multiBodies[i]));
            selected += count;
            total += group->childCount();
        }
        if (!selected) return removing() ? QStringLiteral("Spunta almeno una regione da eliminare.")
                                        : QStringLiteral("Spunta almeno una regione da conservare.");
        if (removing() && selected == total) return QStringLiteral("Deve rimanere almeno una regione.");
        return {};
    };
    const auto refreshMultiplePreview = [&] {
        if ((!multipleSurfaces() && !shared()) || pickingOperands() || !multiError.isEmpty()) return;
        updateRegionView();
        const auto d = current();
        QString error = regionSelectionError();
        if (!error.isEmpty()) {
            publishRegionPreview(d, {}, {});
            scope.label->setText(error);
            return;
        }
        QVector<ForgeCad::ForgeBody> results;
        const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
        for (int i = 0; i < regionTree->topLevelItemCount(); ++i) {
            const auto *group = regionTree->topLevelItem(i);
            QVector<ForgeCad::ForgeBody> kept;
            for (int j = 0; j < group->childCount(); ++j)
                if (retained(group->child(j)->checkState(0) == Qt::Checked)) kept.append(multiPieces[i][j].geometry);
            if (!shared()) {
                results += kept;
                continue;
            }
            if (kept.isEmpty()) continue;
            auto body = kept.size() == 1 ? kept.front() : sewRegions(kept, error);
            if (!body) {
                publishRegionPreview(d, {}, {}, error);
                return;
            }
            results.append(body);
        }
        const auto geometry = shared() ? ForgeCad::forgeCollectTrim(results, &error)
            : results.size() == 1 ? results.front() : sewRegions(results, error);
        BodyDisplay display;
        if (geometry) ForgeCad::forgeTessellate(*geometry, 0, display);
        publishRegionPreview(d, geometry, display, error);
    };
    const auto refreshMultiple = [&] {
        const auto bodies = regionBodies();
        const auto d = current();
        const bool reciprocal = bothBox->isChecked();
        if (multipleSurfaces()) {
            const QSignalBlocker block(multiTools);
            for (int i = 0; i < multiTools->count(); ++i) {
                auto *item = multiTools->item(i);
                const bool enabled = item->data(Qt::UserRole).toInt() != bodies.front();
                item->setFlags(enabled ? item->flags() | Qt::ItemIsEnabled : item->flags() & ~Qt::ItemIsEnabled);
                if (!enabled) item->setCheckState(Qt::Unchecked);
            }
        }
        const QString key = shared() ? QStringLiteral("%1/%2/%3").arg(d.secondBody).arg(d.trimPlane).arg(d.sketchIndex) : QString();
        if (multiBodies != bodies || multiReciprocal != reciprocal || key != sharedKey) {
            QVector<int> previous;
            QVector<QVector<SpatialPoint>> marks;
            if (shared() && key == sharedKey) {
                previous = multiBodies;
                marks = chosenRegions();
            } else if (multiBodies.isEmpty() && replaced >= 0 && definition.feature == BodyFeature::SheetTrim) {
                if (shared() && !definition.trimProject
                    && (definition.trimSharedTool || definition.trimRegions.isEmpty())
                    && d.secondBody == definition.secondBody && d.trimPlane == definition.trimPlane
                    && d.sketchIndex == definition.sketchIndex) {
                    previous = QVector<int>{definition.firstBody} + definition.booleanTools;
                    marks = definition.trimRegions;
                    const auto &p = definition.trimKeep;
                    if (!definition.trimSharedTool) marks = {{{p.x, p.y, p.z}}};
                    if (definition.trimBoth) {
                        previous.append(definition.secondBody);
                        const auto &q = definition.trimToolKeep;
                        if (!definition.trimSharedTool) marks.append(QVector<SpatialPoint>{{q.x, q.y, q.z}});
                    }
                } else if (multipleSurfaces() && !definition.trimSharedTool
                           && bodies == savedBodies && reciprocal == definition.trimBoth) {
                    previous = savedBodies;
                    marks = definition.trimRegions;
                }
            }
            sharedKey = key;
            multiBodies = bodies;
            multiReciprocal = reciprocal;
            multiPieces.clear();
            multiError.clear();
            const QSignalBlocker block(regionTree);
            regionTree->clear();
            if (shared()) {
                QApplication::setOverrideCursor(Qt::WaitCursor);
                const auto sources = selectedBodies();
                for (int body : sources) {
                    QString error;
                    auto parts = viewport->sheetPieces(body, d.secondBody, d.trimPlane, d.sketchIndex, &error);
                    if (parts.size() < 2) {
                        if (multiError.isEmpty()) multiError = QStringLiteral("%1: %2").arg(label(body), error);
                        parts.clear();
                    }
                    multiPieces.append(std::move(parts));
                }
                if (reciprocal) {
                    const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
                    QVector<ForgeCad::ForgeBody> cutters{viewport->extrusions().at(d.secondBody).forgeBody};
                    for (int body : sources) cutters.append(viewport->extrusions().at(body).forgeBody);
                    QString error;
                    const auto tool = ForgeCad::forgeTrimSurfacePieces(cutters, false, &error);
                    if (tool.isEmpty() && multiError.isEmpty())
                        multiError = QStringLiteral("Strumento %1: %2").arg(label(d.secondBody), error);
                    multiPieces.append(tool.value(0));
                }
                QApplication::restoreOverrideCursor();
            } else if (bodies.size() < 2) {
                multiError = QStringLiteral("Scegli almeno una superficie di taglio.");
            } else {
                QVector<ForgeCad::ForgeBody> operands;
                for (int body : bodies) operands.append(viewport->extrusions().at(body).forgeBody);
                QApplication::setOverrideCursor(Qt::WaitCursor);
                {
                    const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
                    multiPieces = ForgeCad::forgeTrimSurfacePieces(operands, reciprocal, &multiError);
                }
                QApplication::restoreOverrideCursor();
            }
            for (int i = 0; i < multiPieces.size(); ++i) {
                const bool toolGroup = shared() && reciprocal && i == multiPieces.size() - 1;
                const auto title = resultBodyLabel(viewport, multiBodies[i], false);
                auto *group = new QTreeWidgetItem(regionTree, {toolGroup ? QStringLiteral("Strumento · ") + title : title});
                group->setData(0, Qt::UserRole, multiBodies[i]);
                if (multiPieces[i].isEmpty()) group->setDisabled(true);
                QVector<int> checked;
                const auto &pieces = multiPieces.at(i);
                const int old = previous.indexOf(multiBodies[i]);
                if (old >= 0 && old < marks.size()) {
                    const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
                    QVector<ForgeCad::ForgeBody> geometries;
                    for (const auto &piece : pieces) geometries.append(piece.geometry);
                    checked = ForgeCad::forgeTrimRegionIndices(geometries, marks.at(old));
                }
                for (int j = 0; j < pieces.size(); ++j) {
                    const auto &piece = pieces.at(j);
                    auto *item = new QTreeWidgetItem(group, {QStringLiteral("Parte %1 (area %2)")
                        .arg(j + 1).arg(piece.area, 0, 'g', 6)});
                    item->setCheckState(0, checked.contains(j) ? Qt::Checked : Qt::Unchecked);
                }
                group->setExpanded(true);
            }
        }
        if (!multiError.isEmpty()) {
            publishRegionPreview(current(), {}, {}, multiError);
            if (std::none_of(multiPieces.cbegin(), multiPieces.cend(), [](const auto &parts) { return !parts.isEmpty(); })) return;
        }
        form->setRowVisible(space, false);
        form->setRowVisible(regionTree, true);
        viewport->setTrimPartPickCallback(multiBodies, multiPieces, [&](int body, int part, EdgePoint) {
            if (auto *group = regionTree->topLevelItem(body))
                if (auto *item = group->child(part)) {
                    regionTree->setCurrentItem(item);
                    item->setCheckState(0, item->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
                }
        });
        setRegionBodies(multiBodies.mid(0, multiPieces.size()));
        refreshMultiplePreview();
    };
    bool chaining = false;  // superficie scelta nella vista, lo strumento segue
    const auto refreshPieces = [&] {
        if (chaining || sheetPicker.handling() || toolPicker.handling() || multiPicker.handling() || targetPicker.handling()) return;
        viewport->setTrimPartPickCallback({}, {}, {});
        form->setRowVisible(focusBox, false);
        const bool between = betweenSurfaces(), multiple = multipleSurfaces();
        form->setRowVisible(toolRow, !between && !multiple);
        form->setRowVisible(multiRow, multiple);
        form->setRowVisible(sheetRow, !shared());
        form->setRowVisible(targetLabel, shared());
        form->setRowVisible(targetRow, shared());
        const int tool = tools.value(toolBox->currentIndex(), -1);
        const bool shapeTool = tool >= 0 && viewport->extrusions().at(tool).forgeBody;
        if (shared()) {
            const QSignalBlocker block(targets);
            int count = 0, available = 0;
            for (int i = 0; i < targets->count(); ++i) {
                auto *item = targets->item(i);
                const bool enabled = item->data(Qt::UserRole).toInt() != tool;
                item->setFlags(item->flags().setFlag(Qt::ItemIsEnabled, enabled));
                item->setHidden(!enabled);
                if (!enabled) item->setCheckState(Qt::Unchecked);
                available += enabled;
                count += item->checkState() == Qt::Checked;
            }
            selectAll->setEnabled(count < available);
            clearAll->setEnabled(count > 0);
            targetLabel->setText(QStringLiteral("Superfici da tagliare (%1)").arg(count));
            if (!shapeTool) {
                const QSignalBlocker reset(bothBox);
                bothBox->setChecked(false);
            }
        }
        form->setRowVisible(space, true);
        form->setRowVisible(regionTree, false);
        for (auto *row : limitRows) form->setRowVisible(row, between);
        const ExtrusionObject d = current();
        form->setRowVisible(methodBox, !between && d.sketchIndex >= 0);
        form->setRowVisible(projectModeBox, !split && !between && d.trimProject);
        for (QWidget *row : {static_cast<QWidget *>(projectReverse),
                             static_cast<QWidget *>(projectNote), static_cast<QWidget *>(projectResult)})
            form->setRowVisible(row, !between && d.trimProject);
        const bool picking = pickingOperands();
        if (!picking) {
            if (choosingLimit >= 0) dialog.setActiveStep(limitLists[choosingLimit]);
            else dialog.setActiveStep(nullptr);
        }
        const bool choosingRegions = !split && !between && !d.trimProject && !picking;
        form->setRowVisible(selectionMode, choosingRegions && d.firstBody >= 0 && (multiple || toolBox->currentIndex() >= 0));
        form->setRowVisible(bothBox, multiple || (shared() && shapeTool));
        bothBox->setText(multiple ? QStringLiteral("Rifila tutti i corpi") :
            d.booleanTools.isEmpty() ? QStringLiteral("Rifila entrambi i corpi") : QStringLiteral("Rifila anche lo strumento"));
        bothBox->setToolTip(multiple ? QStringLiteral("Ogni superficie taglia tutte le altre.")
            : QStringLiteral("Le superfici dividono anche lo strumento. Scegli liberamente le parti di ciascuno."));
        const bool pickingList = multiPicker.active() || targetPicker.active();
        finishToolPick->setText(targetPicker.active() && toolBox->currentIndex() < 0 ? QStringLiteral("Scegli strumento")
            : targetPicker.active() && d.trimProject ? QStringLiteral("Mostra anteprima") : QStringLiteral("Mostra suddivisione"));
        finishToolPick->setVisible(pickingList);
        finishToolPick->setEnabled(!targetPicker.active() || d.firstBody >= 0);
        ok->setVisible(!pickingList);
        ok->setEnabled(!picking);
        QVector<GeometryRef> marks;
        for (int i = 0; i < 2; ++i) {
            limitLists[i]->setReferences(limits[i].kind == 5 ? QVector<GeometryRef>{limits[i]} : QVector<GeometryRef>{});
            limitPicks[i]->setText(choosingLimit == i ? QStringLiteral("Termina selezione") : QStringLiteral("Scegli faccia"));
            if (between && limits[i].kind == 5) marks.append(limits[i]);
        }
        if (between) {
            GeometryRef source; source.kind = 11; source.index = d.firstBody;
            marks.append(source);
        }
        viewport->setReferenceMarks(marks);
        QVector<int> pickableTools;
        if (pickingList) {
            pickableTools = surfaceTools;
            if (multiPicker.active()) pickableTools.removeAll(d.firstBody);
            if (targetPicker.active()) pickableTools.removeAll(d.secondBody);
        }
        viewport->setPickBodies(pickableTools);
        if (picking) {
            viewport->clearPreview();
            scope.label->setText(sheetPicker.active() ? (split ? QStringLiteral("Clicca nella vista la superficie da dividere.")
                                                               : QStringLiteral("Clicca nella vista la superficie da tagliare."))
                : targetPicker.active() ? QStringLiteral("Clicca una o più superfici da tagliare.")
                : multiPicker.active() ? QStringLiteral("Clicca i corpi di taglio nella vista.") :
                  QStringLiteral("Scegli lo strumento nella vista o in elenco."));
            return;
        }
        if (d.firstBody < 0 || (!between && !multiple && toolBox->currentIndex() < 0)) {
            viewport->clearPreview();
            ok->setEnabled(false);
            scope.label->setText(d.firstBody < 0
                ? (split ? QStringLiteral("Scegli la superficie da dividere.") : QStringLiteral("Scegli le superfici da tagliare."))
                : QStringLiteral("Scegli uno strumento."));
            return;
        }
        if (split) {
            projectResult->clear();
            scope.request(d);
            return;
        }
        if (between) {
            const auto body = viewport->extrusions().at(d.firstBody).forgeBody;
            if (!body || body->isSheet()) {
                viewport->clearPreview();
                scope.label->setText(QStringLiteral("Il taglio tra due superfici richiede un corpo contenente solidi."));
            } else if (choosingLimit >= 0 || limits[0].kind != 5 || limits[1].kind != 5) {
                viewport->clearPreview();
                scope.label->setText(QStringLiteral("Scegli le due facce limite."));
            } else scope.request(d);
            return;
        }
        if (d.trimProject) {
            projectResult->clear();
            scope.request(d);
            return;
        }
        refreshMultiple();
    };
    const std::array<BodyPicker *, 4> pickers{&sheetPicker, &toolPicker, &multiPicker, &targetPicker};
    for (BodyPicker *picker : pickers) {
        picker->changed = refreshPieces;
        picker->message = [&](const QString &text, bool) { scope.label->setText(text); };
    }
    targetPicker.changed = multiPicker.changed = [&] {
        refreshPieces();
        if (!pickingOperands() && regionTree->isVisibleTo(&dialog))
            if (auto *scroll = dialog.findChild<QScrollArea *>(QStringLiteral("functionDialogScroll")))
                scroll->ensureWidgetVisible(regionTree);
    };
    QObject::connect(finishToolPick, &QPushButton::clicked, &dialog, [&] {
        auto &picker = targetPicker.active() ? targetPicker : multiPicker;
        const bool chooseTool = targetPicker.active() && toolBox->currentIndex() < 0;
        picker.stop();
        if (chooseTool) toolPicker.start(true);
        picker.changed();
    });
    viewport->setReferencePickCallback([&](bool picked, GeometryRef ref) {
        if (sheetPicker.active()) {
            chaining = !betweenSurfaces() && !multipleSurfaces() && initialSelectionPending && sheetPicker.waiting();
            sheetPicker.handle(picked, ref);
            if (chaining && picked && !sheetPicker.active()) toolPicker.start(true);  // poi lo strumento
            chaining = false;
            refreshPieces();
            return;
        }
        if (toolPicker.handle(picked, ref) || multiPicker.handle(picked, ref) || targetPicker.handle(picked, ref)) return;
        const int slot = choosingLimit;
        choosingLimit = -1;
        if (betweenSurfaces() && picked && slot >= 0 && ref.kind == 5) limits[slot] = ref;
        refreshPieces();
    });
    for (BodyPicker *picker : pickers)
        picker->starting = [&, picker] {
            for (auto *other : pickers) if (other != picker) other->stop();
            choosingLimit = -1;
            viewport->cancelReferencePick();
        };
    QObject::connect(modeBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        for (auto *picker : pickers) picker->stop();
        choosingLimit = -1;
        initialSelectionPending = false;
        viewport->cancelReferencePick();
        viewport->clearPreview();
        refreshPieces();
    });
    for (int i = 0; i < 2; ++i) {
        QObject::connect(limitPicks[i], &QPushButton::clicked, &dialog, [&, i] {
            for (auto *picker : pickers) picker->stop();
            initialSelectionPending = false;
            viewport->cancelReferencePick();
            if (choosingLimit == i) choosingLimit = -1;
            else {
                choosingLimit = i;
                const QString error = viewport->beginReferencePick(ForgeCad::DatumRoleFace, replaced);
                if (!error.isEmpty()) {
                    choosingLimit = -1;
                    scope.label->setText(error);
                    return;
                }
            }
            refreshPieces();
        });
        QObject::connect(limitRemoves[i], &QPushButton::clicked, &dialog, [&, i] {
            limits[i] = {};
            choosingLimit = -1;
            viewport->cancelReferencePick();
            refreshPieces();
        });
        QObject::connect(reverse[i], &QCheckBox::toggled, &dialog, refreshPieces);
    }
    QObject::connect(selectionMode, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(sheetBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(toolBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (!toolPicker.handling()) {
            targetPicker.stop();
            toolPicker.stop();
        }
        refreshPieces();
    });
    const auto setTargets = [&](Qt::CheckState state) {
        const QSignalBlocker block(targets);
        for (int i = 0; i < targets->count(); ++i) {
            auto *item = targets->item(i);
            if (item->flags().testFlag(Qt::ItemIsEnabled)) item->setCheckState(state);
        }
        refreshPieces();
    };
    QObject::connect(selectAll, &QPushButton::clicked, &dialog, [&] { setTargets(Qt::Checked); });
    QObject::connect(clearAll, &QPushButton::clicked, &dialog, [&] { setTargets(Qt::Unchecked); });
    QObject::connect(targets, &QListWidget::itemChanged, &dialog, refreshPieces);
    QObject::connect(multiTools, &QListWidget::itemChanged, &dialog, refreshPieces);
    QObject::connect(regionTree, &QTreeWidget::itemChanged, &dialog, refreshMultiplePreview);
    QObject::connect(focusBox, &QComboBox::currentIndexChanged, &dialog, updateRegionView);
    QObject::connect(bothBox, &QCheckBox::toggled, &dialog, refreshPieces);
    QObject::connect(methodBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(projectModeBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(projectReverse, &QCheckBox::toggled, &dialog, refreshPieces);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (initialSelectionPending) {
        if (shared()) targetPicker.start(true);
        else sheetPicker.start(true);
    }
    refreshPieces();
    const auto run = [&] {
        if (selectedBodies().isEmpty())
            return split ? QStringLiteral("Scegli la superficie da dividere.") : QStringLiteral("Scegli le superfici da tagliare.");
        if (!betweenSurfaces() && !multipleSurfaces() && toolBox->currentIndex() < 0)
            return split ? QStringLiteral("Scegli uno strumento.") : QStringLiteral("Scegli uno strumento per il taglio.");
        if (pickingOperands()) return QStringLiteral("Completa la selezione dei corpi.");
        if (split) return apply(current());
        if (betweenSurfaces()) {
            if (choosingLimit >= 0) return QStringLiteral("Termina la selezione della faccia.");
            if (limits[0].kind != 5 || limits[1].kind != 5) return QStringLiteral("Scegli due facce limite.");
            const auto body = viewport->extrusions().at(current().firstBody).forgeBody;
            if (!body || body->isSheet()) return QStringLiteral("Scegli un corpo contenente solidi da tagliare.");
            return apply(current());
        }
        if (current().trimProject) return apply(current());
        if (multiBodies != regionBodies() || multiReciprocal != bothBox->isChecked()) refreshPieces();
        if (!multiError.isEmpty()) return multiError;
        if (const auto message = regionSelectionError(); !message.isEmpty()) return message;
        const QString error = viewport->previewError();
        return error.isEmpty() ? apply(current()) : error;
    };
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, run);
    viewport->setTrimPartPickCallback({}, {}, {});
    viewport->setPickBodies({});
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    if (replaced >= 0) viewport->setPanelEditContext(-1);
    viewport->setReferenceMarks({});
    return applied;
}

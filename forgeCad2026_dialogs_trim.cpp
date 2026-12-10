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
    // Superficie e strumento: i corpi che esistono in quel punto della storia, non le feature.
    const QVector<int> savedBodies = QVector<int>{definition.firstBody, definition.secondBody} + definition.booleanTools;
    const bool split = definition.trimKeepAll;
    const QVector<int> sheets = operandBodies(viewport, replaced, savedBodies, [split](const ExtrusionObject &body) {
        return !split || (body.forgeBody && body.forgeBody->isSheet());
    });
    QVector<int> tools = operandBodies(viewport, replaced, savedBodies, [](const ExtrusionObject &) { return true; });
    const int historyEnd = replaced >= 0 ? replaced : int(viewport->extrusions().size());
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
    if (viewport) ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(title);
    auto *form = dialog.createScrollableForm();
    auto *modeBox = new QComboBox(&dialog);
    modeBox->setObjectName(QStringLiteral("trimMode"));
    modeBox->addItems({QStringLiteral("Con uno strumento"), QStringLiteral("Tra due superfici (solidi)"),
                       QStringLiteral("Con più superfici")});
    modeBox->setCurrentIndex(!definition.trimRegions.isEmpty() ? 2 :
                             definition.feature == BodyFeature::SurfaceTools && definition.surfaceTool.mode == 5 ? 1 : 0);
    form->addRow(QStringLiteral("Tipo di taglio:"), modeBox);
    form->setRowVisible(modeBox, !split);
    const auto betweenSurfaces = [&] { return !split && modeBox->currentIndex() == 1; };
    const auto multipleSurfaces = [&] { return !split && modeBox->currentIndex() == 2; };
    auto *sheetBox = new QComboBox(&dialog), *toolBox = new QComboBox(&dialog), *partBox = new QComboBox(&dialog);
    auto *bothBox = new QCheckBox(QStringLiteral("Rifila entrambi i corpi"), &dialog);
    auto *toolPartBox = new QComboBox(&dialog);
    sheetBox->setObjectName(QStringLiteral("trimSource"));
    toolBox->setObjectName(QStringLiteral("trimTool"));
    partBox->setObjectName(QStringLiteral("trimPart"));
    toolPartBox->setObjectName(QStringLiteral("trimToolPart"));
    bothBox->setObjectName(QStringLiteral("trimBoth"));
    bothBox->setChecked(definition.trimBoth);
    for (auto *box : {partBox, toolPartBox})
        box->setPlaceholderText(QStringLiteral("Scegli una parte"));
    bothBox->setToolTip(QStringLiteral("Conserva una parte di ciascun corpo e rimuove da entrambi le porzioni oltre l'intersezione."));
    for (int index : sheets) sheetBox->addItem(label(index));
    for (int index : tools) toolBox->addItem(label(index));
    const int sketchStart = int(tools.size());
    for (const SketchObject &sketch : viewport->sketches()) toolBox->addItem(QStringLiteral("Schizzo: ") + sketch.name);
    const int planeStart = sketchStart + int(viewport->sketches().size());
    for (const QString &plane : planeNames()) toolBox->addItem(plane);
    sheetBox->setPlaceholderText(split ? QStringLiteral("Scegli una superficie") : QStringLiteral("Scegli un corpo"));
    toolBox->setPlaceholderText(QStringLiteral("Scegli uno strumento"));
    if (split) toolBox->setCurrentIndex(-1);
    const int savedSheet = int(sheets.indexOf(definition.firstBody));
    sheetBox->setCurrentIndex(replaced >= 0 ? savedSheet : qMax(0, savedSheet));
    if (definition.secondBody >= 0 && (replaced >= 0 || tools.contains(definition.secondBody)))
        toolBox->setCurrentIndex(int(tools.indexOf(definition.secondBody)));
    else if (definition.sketchIndex >= 0 && definition.sketchIndex < viewport->sketches().size())
        toolBox->setCurrentIndex(sketchStart + definition.sketchIndex);
    else if (definition.secondBody < 0 && definition.firstBody >= 0 && (!split || replaced >= 0))
        toolBox->setCurrentIndex(planeStart + qBound(0, definition.trimPlane, 2));
    else if (!split) {
        // Il primo corpo che non e' la superficie.
        for (int k = 0; k < tools.size(); ++k)
            if (tools.at(k) != sheets.value(sheetBox->currentIndex(), -1)) {
                toolBox->setCurrentIndex(k);
                break;
            }
    }
    // Superficie e strumento si scelgono anche cliccandoli nella vista: per una
    // funzione nuova senza superficie selezionata prima la superficie, poi lo strumento.
    BodyPicker sheetPicker(dialog, viewport, replaced, sheets, sheetBox), toolPicker(dialog, viewport, replaced, tools, toolBox);
    toolPicker.acceptSketches(sketchStart);
    sheetPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    toolPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    form->addRow(split ? QStringLiteral("Superficie da dividere:") : QStringLiteral("Corpo o superficie da tagliare:"),
                 sheetPicker.row(sheetBox, Qt::Vertical));
    auto *toolRow = toolPicker.row(toolBox, Qt::Vertical);
    form->addRow(QStringLiteral("Strumento (corpo, superficie, piano o schizzo):"), toolRow);
    QVector<int> surfaceTools;
    auto *multiTools = new QListWidget(&dialog);
    multiTools->setObjectName(QStringLiteral("trimMultipleTools"));
    multiTools->setMaximumHeight(144);
    for (int index : sheets) {
        if (split || !viewport->extrusions().at(index).forgeBody) continue;
        surfaceTools.append(index);
        auto *item = new QListWidgetItem(label(index), multiTools);
        item->setData(Qt::UserRole, index);
        item->setCheckState(index != definition.firstBody && savedBodies.contains(index) ? Qt::Checked : Qt::Unchecked);
    }
    BodyPicker multiPicker(dialog, viewport, replaced, surfaceTools, nullptr, multiTools);
    multiPicker.setActiveButtonText(QStringLiteral("Termina selezione"));
    auto *multiRow = multiPicker.row(multiTools, Qt::Vertical);
    form->addRow(QStringLiteral("Superfici di taglio:"), multiRow);
    auto *regionTree = new QTreeWidget(&dialog);
    regionTree->setObjectName(QStringLiteral("trimRegions"));
    regionTree->setHeaderHidden(true);
    regionTree->setMaximumHeight(235);
    form->addRow(QStringLiteral("Regioni da conservare:"), regionTree);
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
    form->addRow(QStringLiteral("Parte da tenere:"), partBox);
    form->addRow(QString(), bothBox);
    form->addRow(QStringLiteral("Parte del secondo corpo:"), toolPartBox);
    auto *focusBox = new QComboBox(&dialog);
    focusBox->setObjectName(QStringLiteral("trimRegionFocus"));
    form->addRow(QStringLiteral("Mostra regioni di:"), focusBox);
    form->setRowVisible(focusBox, false);
    auto *choiceHelp = new QLabel(&dialog);
    choiceHelp->setWordWrap(true);
    setFunctionMessageRole(choiceHelp, FunctionMessageRole::Information, true);
    choiceHelp->setMaximumWidth(360);
    form->addRow(QStringLiteral("Scelta nella vista:"), choiceHelp);
    const PreviewScope scope(viewport, dialog, form, replaced);
    {
        FunctionMessage *previewLabel = scope.label;
        viewport->setPreviewCallback([previewLabel, projectResult, viewport](const QString &error) {
            setFunctionPreviewResult(previewLabel, error);
            projectResult->setText(error.isEmpty() ? viewport->previewNotice() : QString());
        });
    }
    QVector<SheetPiece> pieces, toolPieces;
    QString piecesKey, toolPiecesKey, piecesError, toolPiecesError;
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->setObjectName(QStringLiteral("trimButtons"));
    auto *ok = buttons->button(QDialogButtonBox::Ok);
    auto *finishToolPick = buttons->addButton(QStringLiteral("Mostra suddivisione"), QDialogButtonBox::ActionRole);
    finishToolPick->setObjectName(QStringLiteral("trimFinishToolPick"));
    bool initialSelectionPending = replaced < 0 && !sheets.contains(definition.firstBody);
    QVector<int> multiBodies;
    QVector<QVector<SheetPiece>> multiPieces;
    bool multiReciprocal = false;
    QString multiError;
    const auto selectedBodies = [&] {
        const int source = sheets.value(sheetBox->currentIndex(), -1);
        if (source < 0) return QVector<int>{};
        QVector<int> checked;
        for (int i = 0; i < multiTools->count(); ++i) {
            const auto *item = multiTools->item(i);
            const int index = item->data(Qt::UserRole).toInt();
            if (index != source && item->checkState() == Qt::Checked) checked.append(index);
        }
        QVector<int> result{source};
        for (int index : savedBodies) {
            if (checked.removeOne(index)) result.append(index);
        }
        return result + checked;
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
        d.firstBody = sheets.value(sheetBox->currentIndex(), -1);
        // Only the active mode contributes operands to regeneration and persistence.
        d.surfaceTool = {};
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
        d.sketchIndex = tool >= sketchStart && tool < planeStart ? tool - sketchStart : -1;
        d.trimPlane = tool >= planeStart ? tool - planeStart : 0;
        d.trimBoth = !split && bothBox->isChecked() && d.secondBody >= 0 && viewport->extrusions().at(d.secondBody).forgeBody;
        d.trimProject = d.sketchIndex >= 0 && methodBox->currentIndex() == 0;
        d.projectionMode = split ? 2 : projectModeBox->currentIndex();
        d.projectionReverse = projectReverse->isChecked();
        if (split) {
            d.trimKeep = {};
            d.trimToolKeep = {};
            return d;
        }
        if (partBox->currentIndex() >= 0 && partBox->currentIndex() < pieces.size())
            d.trimKeep = pieces.at(partBox->currentIndex()).point;
        if (toolPartBox->currentIndex() >= 0 && toolPartBox->currentIndex() < toolPieces.size())
            d.trimToolKeep = toolPieces.at(toolPartBox->currentIndex()).point;
        return d;
    };
    const auto updateRegionView = [&] {
        QVector<QVector<int>> kept;
        if (multipleSurfaces()) {
            kept.resize(regionTree->topLevelItemCount());
            for (int i = 0; i < kept.size(); ++i) {
                const auto *group = regionTree->topLevelItem(i);
                for (int j = 0; j < group->childCount(); ++j)
                    if (group->child(j)->checkState(0) == Qt::Checked) kept[i].append(j);
            }
        } else {
            kept = {{partBox->currentIndex()}, {toolPartBox->currentIndex()}};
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
        form->setRowVisible(focusBox, !bodies.isEmpty());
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
    const auto refreshPreview = [&] {
        if (betweenSurfaces() || multipleSurfaces()) return;
        updateRegionView();
        const ExtrusionObject d = current();
        const int firstPart = partBox->currentIndex();
        const int secondPart = toolPartBox->currentIndex();
        const bool divided = pieces.size() >= 2 && (!d.trimBoth || toolPieces.size() >= 2);
        const bool selected = firstPart >= 0 && (!d.trimBoth || secondPart >= 0);
        if (!divided) {
            ok->setEnabled(false);
            return;
        }
        if (!selected) {
            publishRegionPreview(d, {}, {});
            scope.label->setText(d.trimBoth ? QStringLiteral("Scegli una parte da conservare per ciascun corpo.")
                                           : QStringLiteral("Scegli la parte da conservare nella vista o nell’elenco."));
            return;
        }
        ForgeCad::ForgeBody geometry = pieces.at(firstPart).geometry;
        BodyDisplay display = pieces.at(firstPart).display;
        QString error;
        if (d.trimBoth) {
            geometry = sewRegions({geometry, toolPieces.at(secondPart).geometry}, error);
            display = {};
            if (geometry) ForgeCad::forgeTessellate(*geometry, 0, display);
        }
        publishRegionPreview(d, geometry, display, error);
    };
    const auto refreshMultiplePreview = [&] {
        if (!multipleSurfaces() || sheetPicker.active() || multiPicker.active() || !multiError.isEmpty()) return;
        updateRegionView();
        QVector<ForgeCad::ForgeBody> kept;
        for (int i = 0; i < regionTree->topLevelItemCount(); ++i) {
            const auto *group = regionTree->topLevelItem(i);
            for (int j = 0; j < group->childCount(); ++j)
                if (group->child(j)->checkState(0) == Qt::Checked) kept.append(multiPieces[i][j].geometry);
        }
        if (kept.isEmpty()) {
            publishRegionPreview(current(), {}, {});
            scope.label->setText(QStringLiteral("Spunta almeno una regione da conservare."));
            return;
        }
        QString error;
        const auto geometry = kept.size() == 1 ? kept.front() : sewRegions(kept, error);
        BodyDisplay display;
        if (geometry) ForgeCad::forgeTessellate(*geometry, 0, display);
        publishRegionPreview(current(), geometry, display, error);
    };
    const auto refreshMultiple = [&] {
        const auto bodies = selectedBodies();
        const bool reciprocal = bothBox->isChecked();
        {
            const QSignalBlocker block(multiTools);
            for (int i = 0; i < multiTools->count(); ++i) {
                auto *item = multiTools->item(i);
                const bool enabled = item->data(Qt::UserRole).toInt() != bodies.front();
                item->setFlags(enabled ? item->flags() | Qt::ItemIsEnabled : item->flags() & ~Qt::ItemIsEnabled);
                if (!enabled) item->setCheckState(Qt::Unchecked);
            }
        }
        if (multiBodies != bodies || multiReciprocal != reciprocal) {
            const bool restore = multiBodies.isEmpty() && replaced >= 0
                && bodies == savedBodies && reciprocal == definition.trimBoth;
            multiBodies = bodies;
            multiReciprocal = reciprocal;
            multiPieces.clear();
            multiError.clear();
            const QSignalBlocker block(regionTree);
            regionTree->clear();
            if (bodies.size() < 2) {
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
                auto *group = new QTreeWidgetItem(regionTree, {label(multiBodies[i])});
                QVector<int> checked;
                const auto &pieces = multiPieces.at(i);
                if (restore && i < definition.trimRegions.size()) {
                    QVector<ForgeCad::ForgeBody> geometries;
                    for (const auto &piece : pieces) geometries.append(piece.geometry);
                    checked = ForgeCad::forgeTrimRegionIndices(geometries, definition.trimRegions.at(i));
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
            return;
        }
        form->setRowVisible(regionTree, true);
        form->setRowVisible(choiceHelp, true);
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
    const auto pickingOperands = [&] {
        return sheetPicker.active() || toolPicker.active() || multiPicker.active();
    };
    bool chaining = false;  // superficie scelta nella vista, lo strumento segue
    std::function<void()> installPartPicker;
    const auto refreshPieces = [&] {
        if (chaining || sheetPicker.handling() || toolPicker.handling() || multiPicker.handling()) return;
        viewport->setTrimPartPickCallback({}, {}, {});
        form->setRowVisible(focusBox, false);
        const bool between = betweenSurfaces(), multiple = multipleSurfaces();
        form->setRowVisible(toolRow, !between && !multiple);
        form->setRowVisible(multiRow, multiple);
        form->setRowVisible(regionTree, false);
        for (auto *row : limitRows) form->setRowVisible(row, between);
        const ExtrusionObject d = current();
        form->setRowVisible(methodBox, !between && d.sketchIndex >= 0);
        form->setRowVisible(projectModeBox, !split && !between && d.trimProject);
        for (QWidget *row : {static_cast<QWidget *>(projectReverse),
                             static_cast<QWidget *>(projectNote), static_cast<QWidget *>(projectResult)})
            form->setRowVisible(row, !between && d.trimProject);
        const bool picking = pickingOperands();
        const bool choosingRegions = !split && !between && !d.trimProject && !picking;
        form->setRowVisible(partBox, choosingRegions && !multiple);
        form->setRowVisible(toolPartBox, choosingRegions && !multiple && d.trimBoth);
        form->setRowVisible(bothBox, !split && !between && !d.trimProject);
        form->setRowVisible(choiceHelp, choosingRegions && !multiple);
        finishToolPick->setVisible(multiPicker.active());
        ok->setVisible(!multiPicker.active());
        ok->setEnabled(!picking);
        bothBox->setText(multiple ? QStringLiteral("Rifila tutti i corpi") : QStringLiteral("Rifila entrambi i corpi"));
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
        if (multiPicker.active()) {
            pickableTools = surfaceTools;
            pickableTools.removeAll(d.firstBody);
        }
        viewport->setPickBodies(pickableTools);
        if (picking) {
            viewport->clearPreview();
            scope.label->setText(sheetPicker.active() ? (split ? QStringLiteral("Clicca nella vista la superficie da dividere.")
                                                               : QStringLiteral("Clicca nella vista la superficie da tagliare."))
                : multiPicker.active() ? QStringLiteral("Clicca i corpi di taglio nella vista.") :
                  QStringLiteral("Clicca nella vista il corpo o lo schizzo che taglia (o scegli un piano nell’elenco)."));
            return;
        }
        if (d.firstBody < 0 || (!between && !multiple && toolBox->currentIndex() < 0)) {
            viewport->clearPreview();
            ok->setEnabled(false);
            scope.label->setText(d.firstBody < 0
                ? (split ? QStringLiteral("Scegli la superficie da dividere.") : QStringLiteral("Scegli il corpo da tagliare."))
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
        if (multiple) {
            bothBox->setEnabled(true);
            bothBox->setToolTip(QStringLiteral("Taglia ciascun corpo con le altre superfici e scegli quali regioni conservare."));
            choiceHelp->setText(QStringLiteral("Clicca una regione verde per aggiungerla o toglierla. Ambra indica le regioni da conservare. "
                                               "Se si coprono, isola un corpo nell’elenco sopra."));
            refreshMultiple();
            return;
        }
        bothBox->setToolTip(QStringLiteral("Conserva una parte di ciascun corpo e rimuove da entrambi le porzioni oltre l’intersezione."));
        if (d.trimProject) {
            projectResult->clear();
            scope.request(d);
            return;
        }
        const bool shapeTool = d.secondBody >= 0 && d.secondBody < viewport->extrusions().size()
            && viewport->extrusions().at(d.secondBody).forgeBody;
        bothBox->setEnabled(shapeTool);
        if (!shapeTool) {
            const QSignalBlocker blocker(bothBox);
            bothBox->setChecked(false);
        }
        toolPartBox->setEnabled(bothBox->isChecked());
        choiceHelp->setText(QStringLiteral("Clicca la regione verde per conservarla. Ambra indica la scelta corrente. "
                                           "Se le regioni si coprono, isola un corpo nell’elenco sopra."));
        const int previousPart = partBox->currentIndex();
        const int previousToolPart = toolPartBox->currentIndex();
        const QString splitKey = QStringLiteral("%1/%2/%3/%4").arg(d.firstBody).arg(d.secondBody).arg(d.trimPlane).arg(d.sketchIndex);
        const bool sameSplit = piecesKey == splitKey;
        const bool restore = piecesKey.isEmpty() && replaced >= 0 && definition.feature == BodyFeature::SheetTrim
            && definition.trimRegions.isEmpty() && !definition.trimProject
            && d.firstBody == definition.firstBody && d.secondBody == definition.secondBody
            && d.trimPlane == definition.trimPlane && d.sketchIndex == definition.sketchIndex;
        if (!sameSplit) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            piecesError.clear();
            pieces = viewport->sheetPieces(d.firstBody, d.secondBody, d.trimPlane, d.sketchIndex, &piecesError);
            QApplication::restoreOverrideCursor();
            piecesKey = splitKey;
        }
        bool sameToolSplit = false;
        if (d.trimBoth && shapeTool) {
            const QString reverseKey = QStringLiteral("%1/%2").arg(d.secondBody).arg(d.firstBody);
            sameToolSplit = toolPiecesKey == reverseKey;
            if (!sameToolSplit) {
                QApplication::setOverrideCursor(Qt::WaitCursor);
                toolPiecesError.clear();
                toolPieces = viewport->sheetPieces(d.secondBody, d.firstBody, 0, -1, &toolPiecesError);
                QApplication::restoreOverrideCursor();
                toolPiecesKey = reverseKey;
            }
        }
        QStringList errors;
        if (pieces.size() < 2)
            errors.append(QStringLiteral("Primo corpo: %1").arg(piecesError.isEmpty()
                ? QStringLiteral("lo strumento non divide la superficie.") : piecesError));
        if (bothBox->isChecked() && toolPieces.size() < 2)
            errors.append(QStringLiteral("Secondo corpo: %1").arg(toolPiecesError.isEmpty()
                ? QStringLiteral("l'intersezione non divide la superficie.") : toolPiecesError));
        const auto fillParts = [viewport](QComboBox *box, const QVector<SheetPiece> &regions,
                                          int previous, const EdgePoint *saved) {
            const QSignalBlocker block(box);
            box->clear();
            if (regions.size() < 2) return;
            for (int i = 0; i < regions.size(); ++i)
                box->addItem(QStringLiteral("Parte %1 (area %2)").arg(i + 1).arg(regions.at(i).area, 0, 'g', 6));
            int selected = previous;
            if (saved) {
                QVector<ForgeCad::ForgeBody> geometries;
                geometries.reserve(regions.size());
                for (const auto &region : regions) geometries.append(region.geometry);
                const ForgeCad::Kernel::PrecisionScope precision(viewport->calculationAccuracy());
                const auto indices = ForgeCad::forgeTrimRegionIndices(geometries, {{saved->x, saved->y, saved->z}});
                selected = indices.value(0, -1);
            }
            box->setCurrentIndex(selected < box->count() ? selected : -1);
        };
        fillParts(partBox, pieces, sameSplit ? previousPart : -1, restore ? &definition.trimKeep : nullptr);
        fillParts(toolPartBox, d.trimBoth ? toolPieces : QVector<SheetPiece>{}, sameToolSplit ? previousToolPart : -1,
                  restore && definition.trimBoth ? &definition.trimToolKeep : nullptr);
        installPartPicker();
        if (!errors.isEmpty()) {
            publishRegionPreview(current(), {}, {}, errors.join(QLatin1Char('\n')));
            choiceHelp->setText(QStringLiteral("Taglio non pronto: verifica che i corpi si intersechino e che l'intersezione divida ciascuno in almeno due regioni. Le eventuali regioni disponibili restano selezionabili."));
            return;
        }
        scope.label->setText(bothBox->isChecked()
            ? QStringLiteral("Clicca nella vista una parte da tenere per ciascun corpo.")
            : QStringLiteral("Clicca nella vista la parte da tenere, oppure sceglila nell'elenco."));
        refreshPreview();
    };
    installPartPicker = [&] {
        const ExtrusionObject d = current();
        const bool both = bothBox->isChecked();
        viewport->setTrimPartPickCallback(d.firstBody, pieces.size() >= 2 ? pieces : QVector<SheetPiece>{},
                                          both ? d.secondBody : -1, both && toolPieces.size() >= 2 ? toolPieces : QVector<SheetPiece>{},
                                          [&](int side, int piece, EdgePoint) {
            const QVector<SheetPiece> &selectedPieces = side == 1 ? toolPieces : pieces;
            QComboBox *selectedBox = side == 1 ? toolPartBox : partBox;
            if (piece < 0 || piece >= selectedPieces.size()) return;
            {
                const QSignalBlocker blocker(selectedBox);
                selectedBox->setCurrentIndex(piece);
            }
            if (pieces.size() < 2 || (bothBox->isChecked() && toolPieces.size() < 2)) {
                updateRegionView();
                return;
            }
            scope.label->setText(QStringLiteral("Parte %1 del %2 corpo scelta nella vista.")
                                 .arg(piece + 1).arg(side == 1 ? QStringLiteral("secondo") : QStringLiteral("primo")));
            refreshPreview();
        });
        QVector<int> bodies;
        if (pieces.size() >= 2) bodies.append(d.firstBody);
        if (both && toolPieces.size() >= 2) bodies.append(d.secondBody);
        setRegionBodies(bodies);
    };
    const std::array<BodyPicker *, 3> pickers{&sheetPicker, &toolPicker, &multiPicker};
    for (BodyPicker *picker : pickers) {
        picker->changed = refreshPieces;
        picker->message = [&](const QString &text, bool) { scope.label->setText(text); };
    }
    multiPicker.changed = [&] {
        refreshPieces();
        if (!multiPicker.active() && regionTree->isVisibleTo(&dialog))
            if (auto *scroll = dialog.findChild<QScrollArea *>(QStringLiteral("functionDialogScroll")))
                scroll->ensureWidgetVisible(regionTree);
    };
    QObject::connect(finishToolPick, &QPushButton::clicked, &dialog, [&] {
        multiPicker.stop();
        multiPicker.changed();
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
        if (toolPicker.handle(picked, ref) || multiPicker.handle(picked, ref)) return;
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
    QObject::connect(sheetBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(toolBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(multiTools, &QListWidget::itemChanged, &dialog, refreshPieces);
    QObject::connect(regionTree, &QTreeWidget::itemChanged, &dialog, refreshMultiplePreview);
    QObject::connect(focusBox, &QComboBox::currentIndexChanged, &dialog, updateRegionView);
    QObject::connect(bothBox, &QCheckBox::toggled, &dialog, refreshPieces);
    QObject::connect(methodBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(projectModeBox, &QComboBox::currentIndexChanged, &dialog, refreshPieces);
    QObject::connect(projectReverse, &QCheckBox::toggled, &dialog, refreshPieces);
    QObject::connect(partBox, &QComboBox::currentIndexChanged, &dialog, refreshPreview);
    QObject::connect(toolPartBox, &QComboBox::currentIndexChanged, &dialog, refreshPreview);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (replaced < 0 && !sheets.contains(definition.firstBody)) sheetPicker.start(true);
    refreshPieces();
    const auto run = [&] {
        if (sheetBox->currentIndex() < 0)
            return split ? QStringLiteral("Scegli la superficie da dividere.") : QStringLiteral("Scegli il corpo da tagliare.");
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
        if (multipleSurfaces()) {
            if (multiBodies != selectedBodies() || multiReciprocal != bothBox->isChecked()) refreshPieces();
            if (!multiError.isEmpty()) return multiError;
            const auto d = current();
            if (std::all_of(d.trimRegions.cbegin(), d.trimRegions.cend(), [](const auto &group) { return group.isEmpty(); }))
                return QStringLiteral("Spunta almeno una regione da conservare.");
            const QString error = viewport->previewError();
            return error.isEmpty() ? apply(d) : error;
        }
        if (current().trimProject) return apply(current());
        if (pieces.size() < 2) return QStringLiteral("Lo strumento non divide la superficie: scegline un altro.");
        if (current().trimBoth && toolPieces.size() < 2)
            return QStringLiteral("L'intersezione non divide il secondo corpo: non si puo' rifilare da entrambi i lati.");
        if (partBox->currentIndex() < 0 || (current().trimBoth && toolPartBox->currentIndex() < 0))
            return QStringLiteral("Scegli le regioni da conservare.");
        const QString error = viewport->previewError();
        return error.isEmpty() ? apply(current()) : error;
    };
    const bool applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog, form, buttons, run);
    viewport->setTrimPartPickCallback({}, {}, {});
    viewport->setPickBodies({});
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    viewport->setReferenceMarks({});
    return applied;
}

#include "forgeCad2026_dialogs.h"
#include "cad_widget_context.h"
#include "cad_icons.h"
#include <QDynamicPropertyChangeEvent>
#include <QStatusBar>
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
#include "cad_loft_diagnostics.h"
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
#include "forgeCad2026_ui_glass.h"
#include "forgeCad2026_operation_illustration.h"
#include <QScopedValueRollback>
#include <QScopeGuard>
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



const QStringList &planeNames() {
    static const QStringList names = {QStringLiteral("Piano XY - Superiore"),
                                      QStringLiteral("Piano XZ - Frontale"),
                                      QStringLiteral("Piano YZ - Destro")};
    return names;
}

DocumentFilePreview::DocumentFilePreview(QWidget *parent ) : QFrame(parent), timer_(this) {
    setObjectName(QStringLiteral("documentFilePreview"));
    setFrameShape(QFrame::StyledPanel);
    setMinimumWidth(330);
    setMaximumWidth(390);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto *title = new QLabel(QStringLiteral("<b>ANTEPRIMA</b>"), this);
    viewport_ = new CadViewport(this);
    viewport_->setObjectName(QStringLiteral("documentPreviewViewport"));
    viewport_->setMinimumSize(300, 230);
    viewport_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    viewport_->setReferencePlanesVisible(false);
    viewport_->setGridVisible(false);
    viewport_->setAxesVisible(false);
    viewport_->setDisplayMode(2);
    message_ = new QLabel(QStringLiteral("Seleziona un documento %1").arg(QGuiApplication::applicationDisplayName()), viewport_);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setStyleSheet(QStringLiteral("background:rgba(20,29,39,220); color:#d7e4ec; padding:12px;"));
    details_ = new QLabel(this);
    details_->setObjectName(QStringLiteral("documentPreviewDetails"));
    details_->setWordWrap(true);
    details_->setTextFormat(Qt::RichText);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("documentPreviewProgress"));
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->hide();
    layout->addWidget(title);
    layout->addWidget(viewport_, 1);
    layout->addWidget(progress_);
    layout->addWidget(details_);
    timer_.setSingleShot(true);
    timer_.setInterval(160);
    connect(&timer_, &QTimer::timeout, this, [this] { startLoading(); });
}

void DocumentFilePreview::setPath(const QString &path) {
    currentPath_ = path;
    ++generation_;
    timer_.stop();
    const QFileInfo info(path);
    if (!info.isFile() || (info.suffix().compare(QLatin1String(ForgeCad::kDocumentSuffix), Qt::CaseInsensitive) != 0
                           && info.suffix().compare(QLatin1String(ForgeCad::kAssemblySuffix), Qt::CaseInsensitive) != 0)) {
        clearPreview(info.isDir() ? QStringLiteral("Seleziona un file .prt o .asm")
                                  : QStringLiteral("Anteprima disponibile per i documenti .prt e .asm"));
        return;
    }
    message_->setText(QStringLiteral("Caricamento anteprima..."));
    message_->show();
    progress_->show();
    details_->setText(QStringLiteral("<b>%1</b>").arg(info.fileName().toHtmlEscaped()));
    timer_.start();
}

void DocumentFilePreview::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    if (message_) message_->setGeometry(viewport_->rect());
}

void DocumentFilePreview::clearPreview(const QString &message) {
    DocumentState empty;
    viewport_->loadPreviewDocument(std::move(empty));
    message_->setText(message);
    message_->setGeometry(viewport_->rect());
    message_->show();
    progress_->hide();
    details_->clear();
}

void DocumentFilePreview::startLoading() {
    const QString path = currentPath_;
    const quint64 request = generation_;
    QPointer<DocumentFilePreview> guard(this);
    QThreadPool::globalInstance()->start(QRunnable::create([guard, path, request] {
        Loaded loaded;
        // La cache puo' provenire da una build precedente: qui serve solo
        // a disegnare il riquadro e non viene mai promossa nel documento.
        loaded.error = ForgeCad::loadDocumentFile(path, loaded.state, true);
        if (loaded.error.isEmpty()) {
            loaded.hasSketches = !loaded.state.sketches.isEmpty();
            for (const ExtrusionObject &body : loaded.state.extrusions)
                loaded.cachedBodies += body.visible && body.forgeBody ? 1 : 0;
            const QFileInfo info(path);
            loaded.details = QStringLiteral("<b>%1</b><br>%2<br>%3 schizzi · %4 corpi")
                .arg(info.fileName().toHtmlEscaped())
                .arg(QLocale().formattedDataSize(info.size()))
                .arg(loaded.state.sketches.size())
                .arg(loaded.state.extrusions.size());
            if (loaded.cachedBodies == 0 && !loaded.state.extrusions.isEmpty())
                loaded.details += QStringLiteral("<br><span style='color:#ffb84d'>Il file non contiene l'anteprima 3D</span>");
        }
        QMetaObject::invokeMethod(qApp, [guard, request, loaded = std::move(loaded)]() mutable {
            if (!guard || request != guard->generation_) return;
            if (!loaded.error.isEmpty()) {
                guard->clearPreview(loaded.error);
                return;
            }
            guard->progress_->hide();
            guard->viewport_->loadPreviewDocument(std::move(loaded.state));
            guard->message_->setVisible(loaded.cachedBodies == 0 && !loaded.hasSketches);
            if (loaded.cachedBodies == 0 && !loaded.hasSketches)
                guard->message_->setText(QStringLiteral("Nessuna geometria visibile"));
            guard->details_->setText(loaded.details);
        }, Qt::QueuedConnection);
    }));
}

WindowLock::WindowLock(QMainWindow *window, CadViewport *target, QWidget *keep) : viewport(target), previousLock(target->interactionLocked()) {
    QList<QWidget *> candidates{window->menuBar()};
    for (QToolBar *bar : window->findChildren<QToolBar *>()) candidates.append(bar);
    for (QDockWidget *dock : window->findChildren<QDockWidget *>()) candidates.append(dock);
    for (QWidget *widget : candidates)
        if (widget && widget->isEnabled()) {
            if (!widget->property("storyboardPanelSelection").toBool()) widget->setEnabled(false);
            widgets.append(widget);
        }
    for (QDialog *dialog : window->findChildren<QDialog *>())
        if (dialog != keep && dialog->isVisible() && !dialog->isAncestorOf(keep) && !keep->isAncestorOf(dialog)
            && dialog->isEnabled()) {
            dialog->setEnabled(false);
            widgets.append(dialog);
        }
    const auto inside = [keep](const QObject *object) {
        for (; object; object = object->parent())
            if (object == keep) return true;
        return false;
    };
    for (QAction *action : window->findChildren<QAction *>())
        if (action->isEnabled() && !inside(action)) {
            action->setEnabled(false);
            actions.append(action);
        }
    viewport->setInteractionLocked(true);
}

WindowLock::~WindowLock() {
    for (const QPointer<QWidget> &widget : widgets)
        if (widget) widget->setEnabled(true);
    for (const QPointer<QAction> &action : actions)
        if (action) action->setEnabled(true);
    viewport->setInteractionLocked(previousLock);
}

namespace {
// Anche un'anteprima creata dopo show() resta nel footer fisso. Il controllo
// della riga rende il passaggio idempotente a riaperture e refresh del layout.
void movePreviewMessageToFooter(QDialog &dialog, QFormLayout *form) {
    if (!form) return;
    auto *preview = dynamic_cast<FunctionMessage *>(dialog.findChild<QPlainTextEdit *>(QStringLiteral("functionPreviewMessage")));
    auto *root = dynamic_cast<QVBoxLayout *>(dialog.layout());
    if (!preview || !root) return;
    int row = -1;
    QFormLayout::ItemRole role;
    form->getWidgetPosition(preview, &row, &role);
    if (row < 0) return;
    const auto taken = form->takeRow(row);
    auto *note = new QWidget(&dialog);
    note->setObjectName(QStringLiteral("functionPreviewFooter"));
    auto *line = new QHBoxLayout(note);
    line->setContentsMargins(0, 10, 0, 0);
    if (taken.labelItem && taken.labelItem->widget()) line->addWidget(taken.labelItem->widget());
    line->addWidget(preview, 1);
    delete taken.labelItem;
    delete taken.fieldItem;
    auto *applyError = dialog.findChild<QWidget *>(QStringLiteral("functionApplyError"));
    const int error = applyError ? root->indexOf(applyError) : -1;
    root->insertWidget(error >= 0 ? error : qMax(0, root->count() - 1), note);
}

// Indicatore esplicito: alcuni temi non disegnano CE_SizeGrip nei pannelli figli.
class PanelResizeGrip final : public QSizeGrip {
public:
    explicit PanelResizeGrip(QWidget *parent):QSizeGrip(parent) {}
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
        auto color=palette().color(QPalette::WindowText);color.setAlpha(180);
        painter.setPen(QPen(color,1.5,Qt::SolidLine,Qt::RoundCap));
        for(int offset:{6,11,16})
            painter.drawLine(QPointF(width()-offset,height()-4),QPointF(width()-4,height()-offset));
    }
};
}

void setFunctionMessageRole(QWidget *widget, FunctionMessageRole role, bool emphasized) {
    const QString value = role == FunctionMessageRole::Information ? QStringLiteral("information")
        : role == FunctionMessageRole::Success ? QStringLiteral("success")
        : role == FunctionMessageRole::Error ? QStringLiteral("error")
        : role == FunctionMessageRole::Hint ? QStringLiteral("hint") : QStringLiteral("normal");
    if (widget->property("functionMessageRole").toString() == value
        && widget->property("functionMessageEmphasized").toBool() == emphasized) return;
    widget->setProperty("functionMessageRole", value);
    widget->setProperty("functionMessageEmphasized", emphasized);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

FunctionMessage::FunctionMessage(QWidget *parent) : QPlainTextEdit(parent) {
    setReadOnly(true);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumWidth(0);
    setMaximumHeight(96);
    setAccessibleName(QStringLiteral("Messaggio della funzione"));
}
FunctionMessage::FunctionMessage(const QString &text, QWidget *parent) : FunctionMessage(parent) { setText(text); }
void FunctionMessage::setText(const QString &text) { if (text != toPlainText()) setPlainText(text); }
QSize FunctionMessage::sizeHint() const { return QSize(240, objectName() == QStringLiteral("functionPreviewMessage") ? 36 : 72); }
QSize FunctionMessage::minimumSizeHint() const { return QSize(80, objectName() == QStringLiteral("functionPreviewMessage") ? 22 : 48); }

namespace {
QColor functionPanelColor(const QWidget *owner) {
    return ForgeCad::uiGlassPalette(owner).color(QPalette::Window).lightness() < 128
        ? QColor(28, 39, 53) : QColor(230, 238, 246);
}
}

namespace {
// Figlio del controllo: segue automaticamente layout, ritaglio e scorrimento,
// senza cambiare la geometria dei campi, le aree cliccabili o il focus.
class StepOutline final : public QWidget {
public:
    explicit StepOutline(QWidget *parent) : QWidget(parent) {
        setObjectName(QStringLiteral("functionStepOutline"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor accent = palette().color(QPalette::Window).lightness() < 128 ? QColor("#ffbf65") : QColor("#0060ad");
        // Non disegnare sopra le frecce o la spunta dei controlli nativi.
        QRectF frame = QRectF(rect()).adjusted(2,2,-2,-2);
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(parentWidget())) {
            if (spin->buttonSymbols() != QAbstractSpinBox::NoButtons) frame.adjust(0,0,-16,0);
        } else if (qobject_cast<QComboBox *>(parentWidget())) frame.adjust(0,0,-20,0);
        else if (qobject_cast<QCheckBox *>(parentWidget()) || qobject_cast<QRadioButton *>(parentWidget()))
            frame.adjust(18,0,0,0);
        painter.setPen(QPen(accent, 2));
        painter.drawRoundedRect(frame, 4, 4);
        painter.setPen(QPen(accent, 4, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(int(frame.left()) + 1, 6, int(frame.left()) + 1, qMax(6, height()-6));
    }
};
}

void configurePickStep(QPushButton *button, const QString &label) {
    button->setCheckable(true);
    QObject::connect(button, &QPushButton::toggled, button, [button, label](bool active) {
        for (auto *parent = button->parentWidget(); parent; parent = parent->parentWidget())
            if (auto *panel = dynamic_cast<FunctionDialogPanel *>(parent)) {
                if (active) panel->setActiveStep(button, label);
                else if (button->property("functionPickActive").toBool()) panel->setActiveStep(nullptr);
                return;
            }
    });
}

void FunctionDialogPanel::setActiveStep(QWidget *control, const QString &label) {
    if (!control && !activeStep_) return;
    if (activeStep_ == control && activeStepLabel_ == label) return;
    if (activeStep_) activeStep_->setProperty("functionPickActive", false);
    activeStep_ = control;
    activeStepLabel_ = label;
    if (control) {
        control->setProperty("functionPickActive", true);
        // Il cambio di fase può mostrare nuove righe. Aspetta il layout
        // e scorri solo entrando nella fase, mai a ogni clic nella vista.
        QTimer::singleShot(0, this, [this, target = activeStep_] {
            if (!target || target != activeStep_ || !target->isVisibleTo(this)) return;
            for (auto *w = target->parentWidget(); w && w != this; w = w->parentWidget())
                if (auto *area = qobject_cast<QScrollArea *>(w)) {
                    area->ensureWidgetVisible(target, 4, 12);
                    break;
                }
        });
    }
    showStep(control, label);
}

void FunctionDialogPanel::showStep(QWidget *control, QString label) {
    if (control) {
        if (label.isEmpty()) label = control->accessibleName();
        if (label.isEmpty()) {
            for (auto *w = control; w && w != this; w = w->parentWidget()) {
                auto *layout = qobject_cast<QFormLayout *>(w->parentWidget()->layout());
                if (!layout) layout = form_;
                auto *caption = layout ? qobject_cast<QLabel *>(layout->labelForField(w)) : nullptr;
                if (caption && !caption->text().isEmpty()) { label = caption->text(); break; }
            }
        }
        if (label.isEmpty())
            if (auto *button = qobject_cast<QAbstractButton *>(control)) label = button->text();
        if (label.isEmpty()) label = control->toolTip();
        label = label.section(QChar('\n'), 0, 0).simplified();
        if (label.endsWith(':')) label.chop(1);
    }
    if (markedControl_ == control && label == stepLabel_) return;
    markedControl_ = control;
    stepLabel_ = label;
    if (stepOutline_) stepOutline_->hide();
    if (control) {
        if (!stepOutline_) stepOutline_ = new StepOutline(control);
        else if (stepOutline_->parentWidget() != control) stepOutline_->setParent(control);
        stepOutline_->setGeometry(control->rect());
        stepOutline_->show();
        stepOutline_->raise();
        stepOutline_->setAccessibleName(label);
    }
    update();
}

FunctionDialogPanel::FunctionDialogPanel(QWidget *parent, bool exclusive, const QString &dockSettingsKey)
        : QDialog(overlayParent(parent)), dockSettingsKey_(dockSettingsKey), exclusive_(exclusive),
          panelColor_(ForgeCad::uiGlassPalette(parent).color(QPalette::Window)), captureTimer_(this) {
    setAttribute(Qt::WA_NoMousePropagation);
    embedded_ = dynamic_cast<CadViewport *>(parentWidget()) != nullptr;
    if (embedded_) {
        // Sottofinestra incorporata: QSizeGrip deve riferirsi al pannello,
        // non alla finestra principale (dove si nasconderebbe se massimizzata).
        setWindowFlags(Qt::SubWindow);
        parentWidget()->installEventFilter(this);
    }
    setObjectName(QStringLiteral("functionDialogPanel"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAutoFillBackground(false);
    setSizeGripEnabled(false);
    setWindowFlag(Qt::MSWindowsFixedSizeDialogHint, false);
    setMinimumSize(320, 236);
    QFont compactFont = font();
    if (compactFont.pointSizeF() > 9.0)
        compactFont.setPointSizeF(qMax(9.0, compactFont.pointSizeF() - 1.0));
    else if (compactFont.pixelSize() > 12)
        compactFont.setPixelSize(compactFont.pixelSize() - 1);
    setFont(compactFont);
    restoreDockPreferences();
    QSettings settings;
    if (!settings.contains(QStringLiteral("view/functionPanelOpacity")))
        settings.setValue(QStringLiteral("view/functionPanelOpacity"), settings.value(QStringLiteral("loft/dialogOpacity"), 88));
    opacity_ = qBound(25, settings.value(QStringLiteral("view/functionPanelOpacity"),
                                         settings.value(QStringLiteral("loft/dialogOpacity"), 88)).toInt(), 100);
    blur_ = qBound(0, settings.value(QStringLiteral("view/functionPanelBlur"), 12).toInt(), 40);
    cornerRadius_ = qBound(0, settings.value(QStringLiteral("view/functionPanelCornerRadius"), 10).toInt(), 40);
    resizeGrip_ = new PanelResizeGrip(this);
    resizeGrip_->setObjectName(QStringLiteral("functionPanelResizeGrip"));
    resizeGrip_->setFixedSize(18, 18);
    resizeGrip_->setToolTip(QStringLiteral("Trascina per ridimensionare il pannello"));
    resizeGrip_->installEventFilter(this);
    // Barra d'intestazione con il nome del comando (windowTitle), disegnata
    // in paintEvent: i layout delle finestre stanno sotto grazie al margine.
    setContentsMargins(0, kHeaderHeight, 0, 0);
    headerClose_ = new QToolButton(this);
    headerClose_->setObjectName(QStringLiteral("functionPanelHeaderClose"));
    headerClose_->setText(QStringLiteral("\u2715"));
    headerClose_->setAutoRaise(true);
    headerClose_->setCursor(Qt::ArrowCursor);
    headerClose_->setFocusPolicy(Qt::NoFocus);
    headerClose_->setToolTip(QStringLiteral("Chiudi (Esc)"));
    headerClose_->setFixedSize(22, 22);
    QFont closeFont = headerClose_->font(); closeFont.setPixelSize(18); headerClose_->setFont(closeFont);
    connect(headerClose_, &QToolButton::clicked, this, &QDialog::reject);
    headerDock_ = createDockButton(this);
    captureTimer_.setSingleShot(true);
    connect(&captureTimer_, &QTimer::timeout, this, [this] { captureSceneBackdrop(); });
    updatePalette();
    qApp->installEventFilter(this);
}

FunctionDialogPanel::~FunctionDialogPanel() {
    if (viewport_) viewport_->removeGlassPanel(reinterpret_cast<quintptr>(this));
}

void FunctionDialogPanel::setHeaderVisible(bool visible) {
    headerVisible_ = visible;
    setContentsMargins(0, visible ? kHeaderHeight : 0, 0, 0);
    if (headerClose_) headerClose_->setVisible(visible);
    if (headerDock_) headerDock_->setVisible(visible && embedded_ && !compact_);
    update();
}

QFormLayout *FunctionDialogPanel::createScrollableForm() {
    if (form_) return form_;
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 0, 12, 12);
    root->setSpacing(7);
    auto *tabs = new QTabWidget(this);
    tabs->setObjectName(QStringLiteral("functionPanelTabs"));
    tabs->setDocumentMode(true);
    tabs->setIconSize(QSize(17, 17));
    auto *page = new QWidget(tabs);
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 7, 0, 0);
    auto *scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("functionDialogScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto *contents = new QWidget(scroll);
    contents->setObjectName(QStringLiteral("functionDialogContents"));
    contents->setAutoFillBackground(false);
    contents->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    scroll->viewport()->setAutoFillBackground(false);
    form_ = new QFormLayout(contents);
    form_->setContentsMargins(0, 0, 0, 0);
    form_->setHorizontalSpacing(7);
    form_->setVerticalSpacing(6);
    form_->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form_->setFormAlignment(Qt::AlignTop);
    form_->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form_->setSizeConstraint(QLayout::SetMinAndMaxSize);
    scroll->setWidget(contents);
    pageLayout->addWidget(scroll, 1);
    tabs->addTab(page, ForgeCad::Gui::operationPanelIcon(sizeIdentity_), sizeIdentity_ == QStringLiteral("fillet") ? QStringLiteral("Costante")
        : sizeIdentity_ == QStringLiteral("chamfer") ? QStringLiteral("Smusso") : QStringLiteral("Parametri"));
    root->addWidget(tabs, 1);
    return form_;
}

QFormLayout *FunctionDialogPanel::createCompactForm() {
    if (form_) return form_;
    compact_ = true;
    dockSide_ = 0;
    fullHeight_ = false;
    headerDock_->hide();
    resizeGrip_->hide();
    setMinimumSize(0, 0);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 8, 12, 10);
    root->setSizeConstraint(QLayout::SetNoConstraint);
    form_ = new QFormLayout;
    form_->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form_->setFormAlignment(Qt::AlignTop);
    form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form_->setHorizontalSpacing(8);
    form_->setVerticalSpacing(6);
    root->addLayout(form_);
    return form_;
}

QColor FunctionDialogPanel::panelColor() const { return panelColor_; }

int FunctionDialogPanel::panelOpacity() const { return opacity_; }

int FunctionDialogPanel::backdropBlur() const { return blur_; }

int FunctionDialogPanel::cornerRadius() const { return cornerRadius_; }

bool FunctionDialogPanel::isEmbedded() const { return embedded_; }

QToolButton *FunctionDialogPanel::createDockButton(QWidget *parent) {
    auto *button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("functionPanelDockMenu"));
    button->setText(QStringLiteral("⋮"));
    button->setFixedSize(22, 22);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setToolTip(QStringLiteral("Aggancio e altezza del pannello"));
    button->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new CadMenu(button);
    auto *group = new QActionGroup(menu);
    const QStringList labels{QStringLiteral("Pannello libero"), QStringLiteral("Aggancia a sinistra"), QStringLiteral("Aggancia a destra")};
    const QStringList names{"functionPanelDockFree", "functionPanelDockLeft", "functionPanelDockRight"};
    for (int side = 0; side < 3; ++side) {
        auto *action = menu->addAction(labels[side]);
        action->setObjectName(names[side]); action->setCheckable(true); action->setData(side); group->addAction(action);
        connect(action, &QAction::triggered, this, [this, side] { setDockSide(side); });
    }
    menu->addSeparator();
    auto *height = menu->addAction(QStringLiteral("Usa tutta l’altezza disponibile"));
    height->setObjectName("functionPanelFullHeight"); height->setCheckable(true);
    connect(height, &QAction::triggered, this, [this](bool checked) { setFullHeight(checked); });
    connect(menu, &QMenu::aboutToShow, this, [this, group, height] {
        for (auto *action : group->actions()) action->setChecked(action->data().toInt() == dockSide_);
        height->setChecked(fullHeight_);
    });
    button->setMenu(menu); button->setVisible(embedded_);
    return button;
}

void FunctionDialogPanel::restoreDockPreferences() {
    if (compact_) return;
    QSettings settings;
    dockSide_ = qBound(0, settings.value(dockSettingsKey_ + QStringLiteral("DockSide"), 0).toInt(), 2);
    fullHeight_ = settings.value(dockSettingsKey_ + QStringLiteral("FullHeight"), false).toBool();
}

void FunctionDialogPanel::setDockSide(int side) {
    if (compact_) return;
    dockSide_ = qBound(0, side, 2);
    QSettings().setValue(dockSettingsKey_ + QStringLiteral("DockSide"), dockSide_);
    applyDockLayout();
}

void FunctionDialogPanel::setFullHeight(bool enabled) {
    if (compact_ || fullHeight_ == enabled) return;
    if (enabled && !preferredPanelSize_.isValid()) preferredPanelSize_ = size();
    fullHeight_ = enabled;
    QSettings().setValue(dockSettingsKey_ + QStringLiteral("FullHeight"), enabled);
    if (!enabled && preferredPanelSize_.isValid()) resize(preferredPanelSize_.boundedTo(maximumPanelSize()));
    applyDockLayout();
}

void FunctionDialogPanel::setViewportTopInset(QWidget *viewport, int top) {
    if (viewport) viewport->setProperty("functionPanelTopInset", qMax(8, top));
}

QRect FunctionDialogPanel::availableViewportRect() const {
    if (!parentWidget()) return {};
    const int top = qMax(8, parentWidget()->property("functionPanelTopInset").toInt());
    return QRect(8, top, qMax(1, parentWidget()->width() - 16),
                 qMax(1, parentWidget()->height() - top - 8));
}

void FunctionDialogPanel::applyDockLayout() {
    if (!embedded_ || !parentWidget() || applyingDock_) return;
    applyingDock_ = true;
    const QRect available = availableViewportRect();
    // Le dimensioni preferite restano intatte quando il viewport si restringe.
    if (preferredMinimumSize_.isValid()) setMinimumSize(preferredMinimumSize_.boundedTo(available.size()));
    QSize target = size().boundedTo(available.size());
    if (fullHeight_) target.setHeight(available.height());
    if (target != size()) resize(target);
    const int right = qMax(available.left(), available.right() - width() + 1);
    const int bottom = qMax(available.top(), available.bottom() - height() + 1);
    const int px = dockSide_ == 1 ? available.left() : dockSide_ == 2 ? right
                                                                               : qBound(available.left(), x(), right);
    const int py = fullHeight_ ? available.top() : qBound(available.top(), y(), bottom);
    const QPoint position = avoidFloatingPanel(available, QRect(QPoint(px, py), size()));
    if (pos() != position) move(position);
    applyingDock_ = false;
}

QPoint FunctionDialogPanel::avoidFloatingPanel(const QRect &available, const QRect &target) {
    if (!floatingPanel_ || dragging_) return target.topLeft();
    floatingPanel_->applyDockLayout();
    const QRect obstacle = floatingPanel_->geometry().adjusted(-8, -8, 8, 8);
    const QList<QPoint> alternatives{
        target.topLeft(), QPoint(available.left(), target.top()),
        QPoint(available.right() - width() + 1, target.top()), QPoint(target.left(), obstacle.top() - height()),
        QPoint(target.left(), obstacle.bottom() + 1)
    };
    for (const QPoint &position : alternatives) {
        const QRect candidate(position, target.size());
        if (!available.contains(candidate) || candidate.intersects(obstacle)) continue;
        if (floatingPanelHidden_) {
            floatingPanelHidden_ = false;
            floatingPanel_->show();
        }
        return position;
    }
    // Con poco spazio il comando resta interamente accessibile. I Vincoli
    // riappaiono appena c'è posto o alla chiusura del comando.
    if (floatingPanel_->isVisible()) {
        floatingPanelHidden_ = true;
        floatingPanel_->hide();
    }
    return target.topLeft();
}

void FunctionDialogPanel::beginEmbeddedMove(const QPoint &globalPosition) {
    if (!embedded_) return;
    dragOffset_ = globalPosition - mapToGlobal(QPoint());
    moveStartGlobal_ = globalPosition; movedPanel_ = false;
    dragging_ = true; raise();
}

void FunctionDialogPanel::updateEmbeddedMove(const QPoint &globalPosition) {
    if (!dragging_ || !parentWidget()) return;
    if (!movedPanel_ && (globalPosition-moveStartGlobal_).manhattanLength() < QApplication::startDragDistance()) return;
    movedPanel_ = true; dockSide_ = 0;
    move(parentWidget()->mapFromGlobal(globalPosition - dragOffset_));
    keepInsideViewport();
}

void FunctionDialogPanel::endEmbeddedMove() {
    dragging_ = false;
    if (!movedPanel_ || !parentWidget()) return;
    if (!compact_) {
        const int gap = parentWidget()->width()-x()-width();
        setDockSide(x() <= 24 ? 1 : gap <= 24 ? 2 : 0);
    }
    movedPanel_ = false;
}

void FunctionDialogPanel::placeAtLeft() {
    if (!embedded_ || !parentWidget()) return;
    if (dockSide_ || fullHeight_) { applyDockLayout(); placed_ = true; return; }
    const QRect available = availableViewportRect();
    resize(size().boundedTo(available.size()));
    move(16, available.top() + qMax(0, (available.height() - height()) / 2));
    keepInsideViewport();
    placed_ = true;
}

void FunctionDialogPanel::setPanelOpacity(int percent) {
    opacity_ = qBound(25, percent, 100);
    updatePalette();
    syncGpuGlass();
    scheduleBackdropCapture(0);
    update();
}

void FunctionDialogPanel::setBackdropBlur(int pixels) {
    blur_ = qBound(0, pixels, 40);
    syncGpuGlass();
    scheduleBackdropCapture(0);
    update();
}

void FunctionDialogPanel::setCornerRadius(int pixels) {
    cornerRadius_ = qBound(0, pixels, 40);
    if(resizeGrip_) {
        const int inset=qCeil(cornerRadius_*(1.0-1.0/std::sqrt(2.0)));
        resizeGrip_->move(width()-resizeGrip_->width()-inset,height()-resizeGrip_->height()-inset);
    }
    syncGpuGlass();
    updateRoundedMask();
    update();
}

void FunctionDialogPanel::reloadAppearance() {
    const auto appearance=ForgeCad::readUiGlassAppearance();
    setPanelOpacity(appearance.opacity);
    setBackdropBlur(appearance.blur);
    setCornerRadius(appearance.radius);
}

void FunctionDialogPanel::mousePressEvent(QMouseEvent *event) {
    raise();
    if (headerVisible_ && event->button() == Qt::LeftButton && event->position().y() < kHeaderHeight)
        beginEmbeddedMove(event->globalPosition().toPoint());
    event->accept();
}
void FunctionDialogPanel::mouseMoveEvent(QMouseEvent *event) {
    if (dragging_) updateEmbeddedMove(event->globalPosition().toPoint());
    event->accept();
}
void FunctionDialogPanel::mouseReleaseEvent(QMouseEvent *event) {
    if (dragging_ && event->button() == Qt::LeftButton) endEmbeddedMove();
    event->accept();
}

void FunctionDialogPanel::mouseDoubleClickEvent(QMouseEvent *event) { event->accept(); }

void FunctionDialogPanel::wheelEvent(QWheelEvent *event) { event->accept(); }

void FunctionDialogPanel::contextMenuEvent(QContextMenuEvent *event) { event->accept(); }

bool FunctionDialogPanel::event(QEvent *event) {
    const bool handled = QDialog::event(event);
    if (compact_ && isVisible() && event->type() == QEvent::LayoutRequest) fitCompactPanel();
    return handled;
}

void FunctionDialogPanel::showEvent(QShowEvent *event) {
    QDialog::showEvent(event);
    updatePalette();
    locateViewport();
    if (exclusive_ && viewport_ && !windowLock_)
        if (auto *window = qobject_cast<QMainWindow *>(ForgeCad::documentWorkspaceWidget(viewport_)))
            windowLock_ = std::make_unique<WindowLock>(window, viewport_, this);
    if (form_ && ForgeCad::Gui::hasOperationIllustration(sizeIdentity_)
        && !findChild<QWidget *>(QStringLiteral("operationIllustration"))) {
        bool existing = false;
        for (QWidget *widget : findChildren<QWidget *>())
            existing = existing || dynamic_cast<FeatureOperationDiagram *>(widget) || dynamic_cast<LoftSelectionDiagram *>(widget);
        if (!existing) {
            const QString presentation = property("operationIllustrationId").toString();
            form_->insertRow(0, new ForgeCad::Gui::OperationIllustration(presentation.isEmpty() ? sizeIdentity_ : presentation, this));
        }
    }
    // Conferma e Annulla restano raggiungibili anche quando il form scorre.
    if (form_) for (auto *buttons : findChildren<QDialogButtonBox *>()) {
        int row = -1; QFormLayout::ItemRole role;
        form_->getWidgetPosition(buttons, &row, &role);
        if (auto *ok = buttons->button(QDialogButtonBox::Ok)) ok->setText(QStringLiteral("Conferma"));
        if (auto *cancel = buttons->button(QDialogButtonBox::Cancel)) cancel->setText(QStringLiteral("Annulla"));
        if (row >= 0 && !compact_) {
            const auto taken = form_->takeRow(row);
            delete taken.labelItem; delete taken.fieldItem;
            auto *root = static_cast<QVBoxLayout *>(layout());
            if (auto *error = findChild<QPlainTextEdit *>(QStringLiteral("functionApplyError"))) {
                form_->getWidgetPosition(error, &row, &role);
                if (row >= 0) {
                    const auto errorRow = form_->takeRow(row);
                    delete errorRow.labelItem; delete errorRow.fieldItem;
                    root->addWidget(error);
                }
            }
            root->addWidget(buttons);
        }
    }
    if (compact_) {
        fitCompactPanel();
    } else {
        movePreviewMessageToFooter(*this, form_);
        restoreDockPreferences();
        initializePanelSize();
    }
    if (exclusive_ && viewport_ && !compact_) {
        for (auto *dialog : viewport_->findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (dialog->isVisible() && dynamic_cast<FloatingPanel *>(dialog)) {
                floatingPanel_ = static_cast<FloatingPanel *>(dialog);
                floatingPanelStartedInSketch_ = viewport_->sketchModeActive();
                break;
            }
        }
    }
    if (embedded_ && !placed_) {
        if (compact_) {
            const QRect available = availableViewportRect();
            const QPoint cursor = parentWidget()->mapFromGlobal(QCursor::pos());
            const QPoint anchor(qBound(available.left(), cursor.x(), available.right()),
                                qBound(available.top(), cursor.y(), available.bottom()));
            constexpr int gap = 12;
            const int x = anchor.x() + gap + width() - 1 <= available.right()
                ? anchor.x() + gap : anchor.x() - gap - width();
            const int y = anchor.y() + gap + height() - 1 <= available.bottom()
                ? anchor.y() + gap : anchor.y() - gap - height();
            move(x, y);
            placed_ = true;
        } else {
            placeAtLeft();
        }
    }
    applyDockLayout();
    raise();
    syncGpuGlass();
    scheduleBackdropCapture(0);
    QTimer::singleShot(0, this, [this] { focusFirstEditor(); });
}

void FunctionDialogPanel::hideEvent(QHideEvent *event) {
    if (viewport_) viewport_->removeGlassPanel(reinterpret_cast<quintptr>(this));
    windowLock_.reset();
    // Il pannello puo' essere aperto esplicitamente anche fuori schizzo.
    // Se invece accompagnava uno schizzo, non riaprirlo dopo la sua uscita.
    if (floatingPanelHidden_ && floatingPanel_ && viewport_
        && (!floatingPanelStartedInSketch_ || viewport_->sketchModeActive()))
        floatingPanel_->show();
    floatingPanelHidden_ = false;
    floatingPanel_.clear();
    QDialog::hideEvent(event);
}

void FunctionDialogPanel::changeEvent(QEvent *event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::WindowTitleChange) {
        if (compact_ && isVisible()) fitCompactPanel();
        update(0, 0, width(), kHeaderHeight);
    }
    if (event->type()==QEvent::PaletteChange || event->type()==QEvent::ApplicationPaletteChange || event->type()==QEvent::StyleChange) {
        // La palette locale serve al contrasto sul vetro. Il colore del pannello
        // viene invece dalla finestra, senza riusare la copia del tema precedente.
        // Il confronto evita ricorsione quando updatePalette imposta la palette locale.
        if(panelColor_!=functionPanelColor(parentWidget())) {
            updatePalette();scheduleBackdropCapture(0);update();
        }
    }
}

void FunctionDialogPanel::moveEvent(QMoveEvent *event) {
    QDialog::moveEvent(event);
    if (embedded_ && placed_) keepInsideViewport();
    syncGpuGlass();
    scheduleBackdropCapture(0);
}

void FunctionDialogPanel::resizeEvent(QResizeEvent *event) {
    QDialog::resizeEvent(event);
    if (embedded_ && placed_) keepInsideViewport();
    if (resizeGrip_) {
        const int inset=qCeil(cornerRadius_*(1.0-1.0/std::sqrt(2.0)));
        resizeGrip_->move(width() - resizeGrip_->width() - inset, height() - resizeGrip_->height() - inset);
        resizeGrip_->raise();
    }
    if (headerClose_) {
        headerClose_->move(width() - headerClose_->width() - 10, (kHeaderHeight - headerClose_->height()) / 2);
        headerClose_->raise();
    }
    if (headerDock_) { headerDock_->move(width()-56, (kHeaderHeight-headerDock_->height())/2); headerDock_->raise(); }
    updateRoundedMask();
    syncGpuGlass();
    scheduleBackdropCapture(0);
}

void FunctionDialogPanel::paintEvent(QPaintEvent *event) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF panelRect = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath panelPath;
    panelPath.addRoundedRect(panelRect, cornerRadius_, cornerRadius_);
    painter.setClipPath(panelPath);
    if ((!viewport_ || !viewport_->gpuGlassAvailable()) && !backdrop_.isNull())
        painter.drawImage(rect(), backdrop_);
    QColor color = panelColor_;
    color.setAlpha(qRound(255.0 * opacity_ / 100.0));
    painter.fillRect(rect(), color);
    if (headerVisible_) {
        // Intestazione coerente con il tema; il fondo quasi opaco mantiene
        // leggibili nome e pulsante di chiusura anche sopra una scena contrastata.
        const QRect header(0, 0, width(), kHeaderHeight);
        auto headerColor=panelColor_;headerColor.setAlpha(235);
        painter.fillRect(header,headerColor);
        painter.fillRect(QRect(18, kHeaderHeight - 1, qMax(0, width() - 36), 1), palette().color(QPalette::Mid));
        QFont font = this->font();
        font.setPixelSize(15);
        font.setWeight(QFont::DemiBold);
        painter.setFont(font);
        painter.setPen(readableText(panelColor_));
        const int right = headerDock_ && headerDock_->isVisible() ? headerDock_->x() - 6
            : headerClose_ && headerClose_->isVisible() ? headerClose_->x() - 6 : width() - 10;
        int titleRight = right;
        if (markedControl_ && markedControl_->isVisibleTo(this) && !stepLabel_.isEmpty() && right >= 164) {
            painter.save();
            QFont small = font;
            small.setPixelSize(12);
            painter.setFont(small);
            const QFontMetrics metrics(small);
            const int badgeWidth = qMin((right - 12) / 2, metrics.horizontalAdvance(stepLabel_) + 20);
            const QRect badge(right - badgeWidth, 4, badgeWidth, kHeaderHeight - 8);
            const QColor accent = panelColor_.lightness() < 128 ? QColor("#ffbf65") : QColor("#0060ad");
            painter.setBrush(accent);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(badge, 6, 6);
            painter.setPen(readableText(accent));
            painter.drawText(badge, Qt::AlignCenter, metrics.elidedText(stepLabel_, Qt::ElideRight, badgeWidth - 12));
            painter.restore();
            titleRight = badge.left() - 6;
        }
        const QRect text(12, 0, qMax(0, titleRight - 12), kHeaderHeight - 2);
        painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                         QFontMetrics(font).elidedText(windowTitle(), Qt::ElideRight, text.width()));
    }
    painter.setClipping(false);
    painter.setPen(QPen(QColor(120, 165, 205, 150), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(panelPath);
    QDialog::paintEvent(event);
}

bool FunctionDialogPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == markedControl_ && stepOutline_) {
        if (event->type() == QEvent::Resize) stepOutline_->setGeometry(markedControl_->rect());
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide) update();
    }
    if (isVisible() && (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)) {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (widget && widget == viewport_ && activeStep_) showStep(activeStep_, activeStepLabel_);
        if (widget && isAncestorOf(widget) && widget != headerDock_ && widget != headerClose_) {
            for (auto *w = widget; w && w != this; w = w->parentWidget()) {
                if (w->isWindow() || qobject_cast<QDialogButtonBox *>(w)) break;
                if (qobject_cast<QLineEdit *>(w) && (qobject_cast<QAbstractSpinBox *>(w->parentWidget())
                    || qobject_cast<QComboBox *>(w->parentWidget()))) continue;
                if (qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w)
                    || qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractItemView *>(w)
                    || qobject_cast<QAbstractButton *>(w) || qobject_cast<QSlider *>(w)
                    || (qobject_cast<QPlainTextEdit *>(w) && !static_cast<QPlainTextEdit *>(w)->isReadOnly())) {
                    if (w == activeStep_) showStep(w, activeStepLabel_);
                    else if (!activeStep_ || !qobject_cast<QAbstractButton *>(w)) showStep(w, {});
                    break;
                }
            }
        }
    }
    if (event->type() == QEvent::ApplicationPaletteChange
        && (watched == qApp || watched == this || (parentWidget() && watched == parentWidget()->window()))) {
        // La palette esplicita e il foglio stile impediscono a Qt di inviare
        // PaletteChange al pannello. Attende l'aggiornamento della finestra.
        QTimer::singleShot(0, this, [this] { updatePalette(); scheduleBackdropCapture(0); update(); });
    }
    if (watched == resizeGrip_) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                resizing_ = true;
                resizeStartGlobal_ = mouse->globalPosition().toPoint();
                resizeStartSize_ = size();
                raise();
            }
            return true;
        }
        if (event->type() == QEvent::MouseMove && resizing_) {
            const QPoint delta = static_cast<QMouseEvent *>(event)->globalPosition().toPoint() - resizeStartGlobal_;
            QSize requested = resizeStartSize_ + QSize(delta.x(), delta.y());
            requested = requested.expandedTo(minimumSize());
            if (embedded_ && parentWidget())
                requested = requested.boundedTo(dockSide_ ? maximumPanelSize() : QSize(qMax(1, availableViewportRect().right() - x() + 1), qMax(1, availableViewportRect().bottom() - y() + 1)));
            if (fullHeight_) requested.setHeight(height());
            resize(requested); applyDockLayout();
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            if (resizing_) storeManualSize();
            resizing_ = false;
            return true;
        }
    }
    if (embedded_ && watched == parentWidget() && isVisible() && isEnabled()) {
        QPoint position;
        bool pointer = false;
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease
            || event->type() == QEvent::MouseButtonDblClick || event->type() == QEvent::MouseMove) {
            position = static_cast<QMouseEvent *>(event)->position().toPoint();
            pointer = true;
        } else if (event->type() == QEvent::Wheel) {
            position = static_cast<QWheelEvent *>(event)->position().toPoint();
            pointer = true;
        }
        if (pointer && geometry().contains(position)) { raise(); event->accept(); return true; }
    }
    const bool insetChanged = event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "functionPanelTopInset";
    if (embedded_ && watched == parentWidget() && (panelSizeInitialized_ || (compact_ && placed_))
        && (event->type() == QEvent::Resize || insetChanged)) {
        if (compact_) fitCompactPanel();
        if (restorePreferredSize_ && preferredPanelSize_.isValid() && !resizing_)
            resize(preferredPanelSize_.boundedTo(maximumPanelSize()));
        keepInsideViewport();
    }
    return QDialog::eventFilter(watched, event);
}

QWidget *FunctionDialogPanel::overlayParent(QWidget *requested) {
    if (!requested) return nullptr;
    if (dynamic_cast<CadViewport *>(requested)) return requested;
    QWidget *root = ForgeCad::documentWorkspaceWidget(requested);
    if (!root) return requested;
    if (auto *viewport = root->findChild<CadViewport *>()) return viewport;
    return requested;
}

void FunctionDialogPanel::keepInsideViewport() {
    applyDockLayout();
}

void FunctionDialogPanel::updateRoundedMask() {
    if (cornerRadius_ <= 0) {
        clearMask();
        return;
    }
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()), cornerRadius_, cornerRadius_);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
}

QColor FunctionDialogPanel::readableText(const QColor &background) {
    // I pannelli mantengono un aspetto scuro/medio anche sopra scene
    // luminose. Il testo nero diventa utile soltanto su un fondo davvero
    // chiaro; una soglia piu' bassa faceva oscillare tutta la palette dopo
    // la prima cattura del framebuffer.
    const double luminance = 0.2126 * background.redF() + 0.7152 * background.greenF() + 0.0722 * background.blueF();
    return luminance > 0.70 ? QColor(20, 24, 29) : QColor(242, 246, 250);
}

void FunctionDialogPanel::applyTransparentStyle() {
    // Il bordo appartiene al controllo esterno, non al suo editor interno.
    // Con un bordo QSS Fusion perde le frecce native. I due settori conici
    // disegnano i triangoli nella palette del pannello anche ad alto DPI.
    // Il colore QSS di QCheckBox sovrascrive anche Text, usato da Fusion per
    // la spunta: lasciare WindowText e Text distinti nella palette. Le liste
    // richiedono Base opaco, altrimenti l'indicatore nativo diventa nero.
    const auto color = [this](QPalette::ColorRole role) { return palette().color(QPalette::Active, role).name(QColor::HexRgb); };
    const bool light = palette().color(QPalette::WindowText).lightness() < 128;
    QString sheet = QStringLiteral(R"(
        QDialog#functionDialogPanel, QScrollArea#functionDialogScroll,
        QScrollArea#functionDialogScroll > QWidget > QWidget, QWidget#functionDialogContents,
        QWidget#loftContents, QWidget#loftFooter { background: transparent; }
        QDialog#functionDialogPanel, QLabel, QRadioButton { color: %1; }
        QPushButton, QToolButton, QLineEdit, QComboBox, QAbstractSpinBox {
            background: %4; color: %2; border: 1px solid %5; border-radius: 6px;
        }
        QAbstractSpinBox, QComboBox, QPushButton { min-height: 20px; }
        QLineEdit { padding: 2px 5px; }
        QComboBox { padding: 2px 22px 2px 5px; }
        QAbstractSpinBox { border-top-right-radius: 0; border-bottom-right-radius: 0; padding-left: 5px; }
        QAbstractSpinBox[buttonSymbols="NoButtons"] { border-radius: 6px; }
        QComboBox::drop-down { border: none; width: 20px; }
        QAbstractSpinBox::up-button, QAbstractSpinBox::down-button {
            width: 16px; border-left: 1px solid %5; background: %15;
        }
        QAbstractSpinBox::up-button:enabled:hover, QAbstractSpinBox::down-button:enabled:hover { background: %9; }
        QAbstractSpinBox::up-button:enabled:pressed, QAbstractSpinBox::down-button:enabled:pressed { background: %6; }
        QAbstractSpinBox::up-arrow, QAbstractSpinBox::down-arrow, QComboBox::down-arrow {
            width: 9px; height: 5px;
        }
        QAbstractSpinBox::up-arrow {
            background: qconicalgradient(cx:0.5, cy:0, angle:180,
                stop:0.17 transparent, stop:0.18 %3, stop:0.32 %3, stop:0.33 transparent);
        }
        QAbstractSpinBox::down-arrow, QComboBox::down-arrow {
            background: qconicalgradient(cx:0.5, cy:1, angle:0,
                stop:0.17 transparent, stop:0.18 %3, stop:0.32 %3, stop:0.33 transparent);
        }
        QAbstractSpinBox QLineEdit, QComboBox QLineEdit { border: none; background: transparent; padding: 0; }
        QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus,
        QPushButton:focus, QPushButton:default, QToolButton:focus { border-color: %10; }
        QPushButton, QToolButton { background: %15; }
        QPushButton { padding: 1px 5px; }
        QPushButton:enabled:hover, QToolButton:enabled:hover { background: %9; border-color: %10; }
        QPushButton:enabled:pressed, QPushButton:checked, QToolButton:enabled:pressed, QToolButton:checked {
            background: %6; color: %7; border-color: %10;
        }
        QAbstractSpinBox:disabled, QLineEdit:disabled, QComboBox:disabled, QPushButton:disabled,
        QToolButton:disabled, QCheckBox:disabled, QRadioButton:disabled { color: %11; }
        QPlainTextEdit { background: transparent; color: %1; border: none; }
        QPlainTextEdit#functionPreviewMessage, QLabel[functionHint="true"] { color: %3; font-size: 11px; }
        QComboBox QAbstractItemView { background: %4; color: %2; border: 1px solid %5; outline: 0; }
        QComboBox QAbstractItemView::item { min-height: 21px; padding: 2px 5px; }
        QComboBox QAbstractItemView::item:hover, QComboBox QAbstractItemView::item:selected { background: %6; color: %7; }
        QAbstractItemView { color: %2; selection-background-color: %6; selection-color: %7; }
        QListWidget, QTreeWidget { background: %4; border: 1px solid %5; border-radius: 5px; }
        QTableWidget { background: %4; alternate-background-color: %8; gridline-color: %5; }
        QHeaderView::section { background: %9; color: %2; border: 0; padding: 7px; }
        QTableCornerButton::section { background: %9; border: 0; }
        QTabBar::tab { padding: 6px 7px; color: %3; border-bottom: 2px solid transparent; }
        QTabBar::tab:selected { color: %7; background: %9; border-bottom: 2px solid %10; }
        QTabBar::tab:hover:!selected { background: %8; }
        QTabWidget::pane { border: 0; background: transparent; }
        QGroupBox { font-weight: 600; }
        QToolButton#functionPanelHeaderClose { color: %3; border: none; background: transparent; }
        QToolButton#functionPanelHeaderClose:hover { color: %2; background: %9; }
        QScrollBar:vertical { background: transparent; width: 9px; margin: 0; }
        QScrollBar:horizontal { background: transparent; height: 9px; margin: 0; }
        QScrollBar::handle { background: %5; border-radius: 4px; min-width: 20px; min-height: 20px; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QSizeGrip#functionPanelResizeGrip { background: transparent; }
        QWidget[functionMessageRole="information"] { color: %12; }
        QWidget[functionMessageRole="success"] { color: %13; }
        QWidget[functionMessageRole="error"] { color: %14; }
        QWidget[functionMessageRole="hint"] { color: %3; }
        QWidget[functionMessageEmphasized="true"] { font-weight: 600; }
    )").arg(color(QPalette::WindowText), color(QPalette::Text), color(QPalette::PlaceholderText),
           color(QPalette::Base), color(QPalette::Mid), color(QPalette::Highlight),
           color(QPalette::HighlightedText), color(QPalette::AlternateBase), color(QPalette::Midlight))
           .arg(color(QPalette::Link), palette().color(QPalette::Disabled, QPalette::Text).name(QColor::HexRgb))
           .arg(light ? "#205781" : "#9fc6e8", light ? "#216330" : "#8ee8a2", light ? "#a32620" : "#ff8a80")
           .arg(color(QPalette::Button));
    // Su un pannello traslucido Windows può disegnare in nero il fondo
    // trasparente dei pulsanti. Il tema dei controlli segue Base, non il
    // colore del testo sovrapposto alla scena, che varia con lo sfondo.
    if (palette().color(QPalette::Base).lightness() >= 128) {
        sheet += QStringLiteral(R"(
            QPushButton, QToolButton { border-color: #8499ad; }
            QPushButton:disabled, QToolButton:disabled { background-color: #e1e8ef; color: #536577; }
            QAbstractSpinBox, QLineEdit, QComboBox {
                selection-background-color: #c6e4f5; selection-color: #16334b;
            }
            QAbstractSpinBox:disabled, QLineEdit:disabled, QComboBox:disabled {
                background-color: #e1e8ef; color: #536577;
            }
        )");
    }
    if (styleSheet() != sheet) setStyleSheet(sheet);
}

void FunctionDialogPanel::setSizeIdentity(const QString &identity, const QStringList &legacyNames) {
    Q_ASSERT(!panelSizeInitialized_);
    sizeIdentity_ = identity;
    legacySizeNames_ = legacyNames;
}
QString FunctionDialogPanel::panelSizeSettingsKey() const {
    if (sizeIdentity_.isEmpty()) return {}; // nessuna preferenza condivisa per pannelli senza identità
    return QStringLiteral("view/functionPanelSizes/v2/") + sizeIdentity_;
}

QSize FunctionDialogPanel::naturalPanelSize() {
    const QList<QScrollArea *> scrolls = findChildren<QScrollArea *>();
    for (QScrollArea *scroll : scrolls) {
        scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
        if (scroll->widget()) {
            if (scroll->widget()->layout()) scroll->widget()->layout()->activate();
            scroll->widget()->adjustSize();
        }
        scroll->updateGeometry();
    }
    if (layout()) layout()->activate();
    const QMargins margins = contentsMargins();
    QSize preferred = (layout() ? layout()->sizeHint() + QSize(margins.left() + margins.right(), margins.top() + margins.bottom()) : sizeHint())
        .expandedTo(minimumSize());
    const int preferredWidth = property("functionPanelPreferredWidth").toInt();
    if (preferredWidth > 0) preferred.setWidth(qMax(minimumWidth(), preferredWidth));
    else if (form_) preferred.setWidth(qBound(minimumWidth(), preferred.width(), qMax(minimumWidth(), 380)));
    return preferred;
}

QSize FunctionDialogPanel::maximumPanelSize() const {
    if (embedded_ && parentWidget())
        return availableViewportRect().size();
    QScreen *screen = QGuiApplication::screenAt(mapToGlobal(rect().center()));
    if (!screen) screen = QGuiApplication::primaryScreen();
    return screen ? screen->availableGeometry().size() - QSize(32, 32) : QSize(1600, 1000);
}

void FunctionDialogPanel::fitCompactPanel() {
    QLayout *content = layout();
    if (!content) return;
    content->activate();
    const QSize available = maximumPanelSize();
    const QSize hint = content->totalSizeHint();
    QFont heading = font();
    heading.setPixelSize(15);
    heading.setWeight(QFont::DemiBold);
    const int titleWidth = QFontMetrics(heading).horizontalAdvance(windowTitle()) + headerClose_->width() + 28;
    const int width = qMin(available.width(), qMax(hint.width(), titleWidth));
    const int height = content->hasHeightForWidth() ? content->totalHeightForWidth(width) : hint.height();
    resize(width, qMin(available.height(), height));
}

void FunctionDialogPanel::initializePanelSize() {
    if (panelSizeInitialized_) return;
    panelSizeInitialized_ = true;
    preferredMinimumSize_ = minimumSize();
    QSettings settings;
    const auto key = panelSizeSettingsKey();
    QSize stored = key.isEmpty() ? QSize() : settings.value(key).toSize();
    if (!stored.isValid() && !key.isEmpty()) {
        // Solo alias espliciti: il vecchio nome condiviso surfaceToolDialog
        // non viene trasferito alle tre operazioni distinte.
        QSize migrated;
        bool conflict = false;
        for (auto name : legacySizeNames_) {
            name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("_"));
            const auto value = settings.value(QStringLiteral("view/functionPanelSizes/") + name).toSize();
            if (!value.isValid()) continue;
            if (migrated.isValid() && migrated != value) conflict = true;
            migrated = value;
        }
        if (migrated.isValid() && !conflict) { stored = migrated; settings.setValue(key, stored); }
    }
    const QRect initial = initialPanelGeometry();
    restorePreferredSize_ = initial.isValid() || !key.isEmpty();
    if (initial.isValid()) {
        stored = initial.size();
        move(initial.topLeft());
        placed_ = true;
    }
    preferredPanelSize_ = (stored.isValid() ? stored : naturalPanelSize()).expandedTo(minimumSize());
    resize(preferredPanelSize_.boundedTo(maximumPanelSize()));
}

void FunctionDialogPanel::storeManualSize() {
    if (!size().isValid()) return;
    preferredPanelSize_ = fullHeight_ && preferredPanelSize_.isValid() ? QSize(width(), preferredPanelSize_.height()) : size();
    const auto key = panelSizeSettingsKey();
    if (!key.isEmpty()) QSettings().setValue(key, preferredPanelSize_);
}

void FunctionDialogPanel::focusFirstEditor() {
    if (!isVisible()) return;
    if (activeStep_) {
        showStep(activeStep_, activeStepLabel_);
        return;
    }
    if (embedded_ && parentWidget() && parentWidget()->window())
        parentWidget()->window()->activateWindow();
    // Nei pannelli incorporati il contenuto passa attraverso il viewport
    // di una QScrollArea: su alcuni compositor la focus chain della
    // QDialog non entra nel widget dello scroll. Cerca prima gli editor
    // reali nell'ordine dei figli, poi usa la catena come ripiego.
    for (QAbstractSpinBox *spin : findChildren<QAbstractSpinBox *>())
        if (spin->isVisibleTo(this) && spin->isEnabled()) {
            spin->setFocus(Qt::OtherFocusReason);
            spin->selectAll();
            return;
        }
    for (QLineEdit *line : findChildren<QLineEdit *>())
        if (line->isVisibleTo(this) && line->isEnabled() && !line->isReadOnly()
            && !qobject_cast<QAbstractSpinBox *>(line->parentWidget())) {
            line->setFocus(Qt::OtherFocusReason);
            line->selectAll();
            return;
        }
    QWidget *fallback = nullptr;
    QWidget *candidate = nextInFocusChain();
    while (candidate && candidate != this) {
        if (candidate->isVisibleTo(this) && candidate->isEnabled()
            && candidate->focusPolicy() != Qt::NoFocus) {
            if (auto *spin = qobject_cast<QAbstractSpinBox *>(candidate)) {
                spin->setFocus(Qt::OtherFocusReason);
                spin->selectAll();
                return;
            }
            if (auto *line = qobject_cast<QLineEdit *>(candidate)) {
                if (!line->isReadOnly() && !qobject_cast<QAbstractSpinBox *>(line->parentWidget())) {
                    line->setFocus(Qt::OtherFocusReason);
                    line->selectAll();
                    return;
                }
            }
            if (!fallback && qobject_cast<QComboBox *>(candidate)) fallback = candidate;
        }
        candidate = candidate->nextInFocusChain();
    }
    if (fallback) fallback->setFocus(Qt::OtherFocusReason);
}

void FunctionDialogPanel::locateViewport() {
    if (viewport_) return;
    QWidget *root = ForgeCad::documentWorkspaceWidget(parentWidget());
    if (!root) return;
    viewport_ = qobject_cast<CadViewport *>(root);
    if (!viewport_) viewport_ = root->findChild<CadViewport *>();
    if (!viewport_) return;
    connect(viewport_, &CadViewport::frameSwapped, this, [this] {
        if (viewport_ && viewport_->renderedFrameSerial() != capturedFrameSerial_)
            scheduleBackdropCapture(66);
    }, Qt::QueuedConnection);
}

void FunctionDialogPanel::scheduleBackdropCapture(int delay) {
    if (!isVisible() || opacity_ >= 100) return;
    if (viewport_ && viewport_->gpuGlassAvailable()) {
        captureTimer_.stop();
        backdrop_ = QImage();
        return;
    }
    if (!captureTimer_.isActive() || delay == 0) captureTimer_.start(delay);
}

void FunctionDialogPanel::syncGpuGlass() {
    if (!viewport_ || !embedded_) return;
    viewport_->setGlassPanel(reinterpret_cast<quintptr>(this), geometry(), blur_, cornerRadius_, isVisible() && opacity_ < 100);
}

QImage FunctionDialogPanel::boxBlurPass(const QImage &source, int radius, bool horizontal) {
    if (radius <= 0 || source.isNull()) return source;
    QImage result(source.size(), QImage::Format_ARGB32_Premultiplied);
    result.setDevicePixelRatio(source.devicePixelRatio());
    const int width = source.width(), height = source.height();
    const int count = 2 * radius + 1;
    if (horizontal) {
        for (int y = 0; y < height; ++y) {
            const QRgb *input = reinterpret_cast<const QRgb *>(source.constScanLine(y));
            QRgb *output = reinterpret_cast<QRgb *>(result.scanLine(y));
            int a = 0, r = 0, g = 0, b = 0;
            for (int k = -radius; k <= radius; ++k) {
                const QRgb pixel = input[qBound(0, k, width - 1)];
                a += qAlpha(pixel); r += qRed(pixel); g += qGreen(pixel); b += qBlue(pixel);
            }
            for (int x = 0; x < width; ++x) {
                output[x] = qRgba(r / count, g / count, b / count, a / count);
                const QRgb removed = input[qBound(0, x - radius, width - 1)];
                const QRgb added = input[qBound(0, x + radius + 1, width - 1)];
                a += qAlpha(added) - qAlpha(removed);
                r += qRed(added) - qRed(removed);
                g += qGreen(added) - qGreen(removed);
                b += qBlue(added) - qBlue(removed);
            }
        }
    } else {
        for (int x = 0; x < width; ++x) {
            int a = 0, r = 0, g = 0, b = 0;
            for (int k = -radius; k <= radius; ++k) {
                const QRgb pixel = reinterpret_cast<const QRgb *>(source.constScanLine(qBound(0, k, height - 1)))[x];
                a += qAlpha(pixel); r += qRed(pixel); g += qGreen(pixel); b += qBlue(pixel);
            }
            for (int y = 0; y < height; ++y) {
                reinterpret_cast<QRgb *>(result.scanLine(y))[x] = qRgba(r / count, g / count, b / count, a / count);
                const QRgb removed = reinterpret_cast<const QRgb *>(source.constScanLine(qBound(0, y - radius, height - 1)))[x];
                const QRgb added = reinterpret_cast<const QRgb *>(source.constScanLine(qBound(0, y + radius + 1, height - 1)))[x];
                a += qAlpha(added) - qAlpha(removed);
                r += qRed(added) - qRed(removed);
                g += qGreen(added) - qGreen(removed);
                b += qBlue(added) - qBlue(removed);
            }
        }
    }
    return result;
}

QImage FunctionDialogPanel::blurScene(QImage image, int radius) {
    if (radius <= 0) return image;
    // Tre filtri box separabili approssimano una gaussiana senza ridurre
    // la risoluzione: linee e silhouette restano morbide ma non a blocchi.
    const int passRadius = qMax(1, radius / 2);
    for (int pass = 0; pass < 3; ++pass) {
        image = boxBlurPass(image, passRadius, true);
        image = boxBlurPass(image, passRadius, false);
    }
    return image;
}

void FunctionDialogPanel::captureSceneBackdrop() {
    if (!isVisible() || opacity_ >= 100) {
        backdrop_ = QImage();
        return;
    }
    locateViewport();
    if (!viewport_ || viewport_->gpuGlassAvailable() || !viewport_->isVisible() || size().isEmpty()) return;
    QImage frame = viewport_->panelBackdropFrame();
    if (frame.isNull()) return;
    // Il pannello e' figlio del viewport: pos() e size() sono nello stesso
    // sistema di coordinate della scena e identificano esattamente cio'
    // che si trova sotto il vetro, anche durante il trascinamento.
    frame.setDevicePixelRatio(1.0);
    const qreal viewportDpr = viewport_->devicePixelRatioF();
    const QSize viewportPixels(qMax(1, qRound(viewport_->width() * viewportDpr)),
                               qMax(1, qRound(viewport_->height() * viewportDpr)));
    if (frame.size() != viewportPixels)
        frame = frame.scaled(viewportPixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // Un pixel di lavoro per pixel logico e' sufficiente per un'immagine
    // volutamente sfocata e riduce fino a quattro volte il costo su HiDPI.
    const QSize scenePixels(qMax(1, width()), qMax(1, height()));
    const QRectF source(x() * viewportDpr, y() * viewportDpr,
                        width() * viewportDpr, height() * viewportDpr);
    QImage scene(scenePixels, QImage::Format_ARGB32_Premultiplied);
    scene.setDevicePixelRatio(1.0);
    scene.fill(Qt::transparent);
    {
        QPainter painter(&scene);
        painter.drawImage(QRectF(QPointF(0, 0), size()), frame, source);
    }
    backdrop_ = blurScene(std::move(scene), blur_);
    capturedFrameSerial_ = viewport_->renderedFrameSerial();
    updatePalette();
    update();
}

void FunctionDialogPanel::updatePalette() {
    if(updatingPalette_)return;
    QScopedValueRollback<bool> guard(updatingPalette_,true);
    // Stesse finiture della bozza Raggio nei due temi dell'applicazione.
    const QColor ownerColor = functionPanelColor(parentWidget());
    const bool dark = ownerColor.lightness() < 128;
    if(panelColor_!=ownerColor){panelColor_=ownerColor;backdrop_=QImage();}
    QColor behind = panelColor_;
    if (!backdrop_.isNull()) {
        // Un solo pixel (prima quello centrale) rendeva il testo instabile:
        // bastava che sotto il centro passasse una faccia chiara per
        // convertire in nero tutte le scritte. Campiona l'intera area con
        // una griglia regolare, abbastanza economica da rifare a ogni frame.
        constexpr int samples = 7;
        int red = 0, green = 0, blue = 0;
        for (int y = 0; y < samples; ++y)
            for (int x = 0; x < samples; ++x) {
                const QColor pixel = backdrop_.pixelColor((2 * x + 1) * backdrop_.width() / (2 * samples),
                                                          (2 * y + 1) * backdrop_.height() / (2 * samples));
                red += pixel.red(); green += pixel.green(); blue += pixel.blue();
            }
        behind = QColor(red / (samples * samples), green / (samples * samples), blue / (samples * samples));
    }
    const double alpha = opacity_ / 100.0;
    const QColor visible = QColor::fromRgbF(alpha * panelColor_.redF() + (1.0 - alpha) * behind.redF(),
                                            alpha * panelColor_.greenF() + (1.0 - alpha) * behind.greenF(),
                                            alpha * panelColor_.blueF() + (1.0 - alpha) * behind.blueF());
    const QColor foreground = readableText(visible);
    QPalette p = ForgeCad::uiGlassPalette(parentWidget());
    const QColor text(dark ? "#dce7f2" : "#203246");
    const QColor muted(dark ? "#a8bbcd" : "#536a80");
    for (QPalette::ColorGroup group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        p.setColor(group, QPalette::Window, ownerColor);
        p.setColor(group, QPalette::WindowText, foreground);
        p.setColor(group, QPalette::Text, text);
        p.setColor(group, QPalette::ButtonText, text);
        p.setColor(group, QPalette::ToolTipText, text);
        p.setColor(group, QPalette::ToolTipBase, QColor(dark ? "#182330" : "#f4f8fc"));
        p.setColor(group, QPalette::HighlightedText, QColor(dark ? "#e5f4ff" : "#16334b"));
        p.setColor(group, QPalette::Highlight, QColor(dark ? "#305472" : "#c6e4f5"));
        p.setColor(group, QPalette::AlternateBase, QColor(dark ? "#1d2b3b" : "#e8f0f8"));
        p.setColor(group, QPalette::Button, QColor(dark ? "#1f2e3f" : "#edf3f9"));
        p.setColor(group, QPalette::Base, QColor(dark ? "#182330" : "#f4f8fc"));
        p.setColor(group, QPalette::Mid, QColor(dark ? "#3b5067" : "#aebfd0"));
        p.setColor(group, QPalette::Midlight, QColor(dark ? "#243447" : "#dbe6f1"));
        p.setColor(group, QPalette::Light, QColor(dark ? "#2a4156" : "#d9eaf6"));
        p.setColor(group, QPalette::Dark, QColor(dark ? "#304253" : "#bfcedc"));
        p.setColor(group, QPalette::Link, QColor(dark ? "#63d3ff" : "#237ea4"));
        p.setColor(group, QPalette::PlaceholderText, muted);
    }
    const QColor disabled(dark ? "#758b9f" : "#63798e");
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, disabled);
    setPalette(p);
    applyTransparentStyle();
}

FeatureOperationDiagram::FeatureOperationDiagram(Kind kind, QWidget *parent ) : QWidget(parent), kind_(kind) {
    setMinimumSize(280, 211);
    setFixedHeight(211);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void FeatureOperationDiagram::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    ForgeCad::Gui::paintOperationIllustration(painter, rect(), kind_ == Extrusion ? QStringLiteral("extrusion")
        : kind_ == Revolution ? QStringLiteral("revolution") : QStringLiteral("sweep"));
}

namespace {
void connectFunctionApply(QDialog &dialog, QFormLayout *form, QDialogButtonBox *buttons,
                          const std::function<QString()> &apply, bool hideWhileApplying, CadViewport *viewport = nullptr) {
    QWidget *errorLabel = nullptr;
    std::function<void(const QString &)> displayError;
    const auto *panel = dynamic_cast<FunctionDialogPanel *>(&dialog);
    if (panel && panel->isCompact()) {
        auto *label = new QLabel(&dialog);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        errorLabel = label;
        displayError = [label](const QString &text) { label->setText(text); };
    } else {
        auto *message = new FunctionMessage(&dialog);
        errorLabel = message;
        displayError = [message](const QString &text) { message->setText(text); };
    }
    errorLabel->setObjectName(QStringLiteral("functionApplyError"));
    setFunctionMessageRole(errorLabel, FunctionMessageRole::Error, true);
    errorLabel->hide();
    int row = -1;
    QFormLayout::ItemRole role;
    form->getWidgetPosition(buttons, &row, &role);
    if (row >= 0) form->insertRow(row, errorLabel);
    else if (auto *box = dynamic_cast<QBoxLayout *>(buttons->parentWidget()->layout()))
        box->insertWidget(qMax(0, box->indexOf(buttons)), errorLabel);
    else
        form->addRow(errorLabel);
    QObject::disconnect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject, Qt::UniqueConnection);
    const QPointer<CadViewport> target(viewport);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                     [&dialog, buttons, errorLabel, displayError, apply, hideWhileApplying, target] {
        // Blocca conferme duplicate senza alterare lo stato di abilitazione
        // impostato dalle verifiche sui riferimenti e sui parametri.
        const QSignalBlocker applying(buttons);
        errorLabel->hide();
        if (hideWhileApplying) {
            dialog.setProperty("functionApplying", true);
            // Nascondere non emette finished. Picker e anteprima restano
            // acquisibili mentre si applica; il runner conserva il lock.
            dialog.hide();
        }
        const quint64 revision = target ? target->buildDiagnosticRevision() : 0;
        const QString error = [&] {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const auto restoreCursor = qScopeGuard([] { QApplication::restoreOverrideCursor(); });
            return apply();
        }();
        if (hideWhileApplying) dialog.setProperty("functionApplying", false);
        if (error.isEmpty()) {
            dialog.accept();
            return;
        }
        const QString visible = ForgeCad::visibleLoftError(error);
        if (target) target->showPanelBuildFailure(&dialog, visible, revision);
        displayError(visible + QStringLiteral("\nCorreggi i valori e riprova, oppure Annulla."));
        errorLabel->show();
        if (hideWhileApplying) dialog.show();
        if (!dynamic_cast<FunctionDialogPanel *>(&dialog)) dialog.adjustSize();
    });
}

bool waitForPanel(QDialog &dialog, const std::function<void()> &onShown) {
    QEventLoop loop;
    bool finished = false;
    QObject::connect(&dialog, &QDialog::finished, &loop, [&] {
        finished = true;
        loop.quit();
    });
    dialog.show();
    if (!finished && onShown) onShown();
    if (!finished) loop.exec();
    return dialog.result() == QDialog::Accepted;
}
}

bool ForgeCad::Gui::runUntilApplied(QDialog &dialog, QFormLayout *form, QDialogButtonBox *buttons,
                                   const std::function<QString()> &apply) {
    connectFunctionApply(dialog, form, buttons, apply, false);
    return dialog.exec() == QDialog::Accepted;
}

bool runFunctionPanel(QMainWindow *window, CadViewport *viewport, QDialog &dialog, QFormLayout *form,
                      QDialogButtonBox *buttons, const std::function<QString()> &apply,
                      const std::function<void()> &onShown) {
    buttons->setObjectName(QStringLiteral("functionCommitButtons"));
    if (auto *ok = buttons->button(QDialogButtonBox::Ok)) ok->setText(QStringLiteral("Conferma"));
    if (auto *cancel = buttons->button(QDialogButtonBox::Cancel)) cancel->setText(QStringLiteral("Annulla"));
    connectFunctionApply(dialog, form, buttons, apply, true, viewport);
    const QPointer<CadViewport> target(viewport);
    // exec() termina anche con hide(). Il runner termina solo con finished.
    if (!window || !viewport) dialog.setModal(true);
    const bool result = window && viewport ? runModeless(window, viewport, dialog, onShown)
                                           : waitForPanel(dialog, onShown);
    if (target) target->clearPanelBuildFailure(&dialog);
    return result;
}

void setFunctionPreviewResult(FunctionMessage *message, const QString &error) {
    message->setText(error.isEmpty() ? QStringLiteral("pronta") : QStringLiteral("non riuscita: ") + error);
}

void addPreviewInspection(CadViewport *viewport, QDialog &dialog, QFormLayout *form) {
    if (!viewport) return;
    auto *tabs = dialog.findChild<QTabWidget *>("functionPanelTabs");
    auto *box = new QWidget(&dialog);
    box->setObjectName("previewInspection");
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(2, 12, 4, 8);
    layout->setSpacing(9);
    if (tabs) {
        auto *page = new QScrollArea(tabs);
        page->setObjectName("previewInspectionPage");
        page->setWidgetResizable(true);
        page->setFrameShape(QFrame::NoFrame);
        page->viewport()->setAutoFillBackground(false);
        page->setWidget(box);
        box->setAutoFillBackground(false);
        tabs->addTab(page, ForgeCad::commandIcon("shapeAnalysis"), QStringLiteral("Analisi"));
    } else {
        form->addRow(box);
    }
    const auto note = [&](const QString &text) {
        auto *label = new QLabel(text, box);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
        return label;
    };
    const auto heading = [&](const QString &text) {
        auto *label = note(text);
        auto font = label->font();
        font.setBold(true);
        label->setFont(font);
    };
    const auto rule = [&] {
        auto *line = new QFrame(box);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        layout->addWidget(line);
    };
    const auto slider = [&](const char *name, const QString &caption, int lo, int hi, int value) {
        auto *row = new QHBoxLayout;
        auto *label = new QLabel(caption,box);
        auto *bar = new QSlider(Qt::Horizontal,box);
        auto *spin = new QSpinBox(box);
        spin->setObjectName(name);
        spin->setAccessibleName(caption);
        bar->setAccessibleName(caption);
        label->setBuddy(spin);
        spin->setRange(lo,hi);
        bar->setRange(lo,hi);
        spin->setValue(value);
        bar->setValue(value);
        QObject::connect(bar,&QSlider::valueChanged,spin,&QSpinBox::setValue);
        QObject::connect(spin,&QSpinBox::valueChanged,bar,&QSlider::setValue);
        label->setMinimumWidth(label->fontMetrics().horizontalAdvance(QStringLiteral("Direzione"))+6);
        spin->setMinimumWidth(spin->fontMetrics().horizontalAdvance(QStringLiteral("−180°"))+34);
        row->addWidget(label);
        row->addWidget(bar,1);
        row->addWidget(spin);
        layout->addLayout(row);
        return spin;
    };
    heading(QStringLiteral("Riflessi"));
    auto *zebra = new QCheckBox(QStringLiteral("Zebra"), box);
    zebra->setObjectName("previewZebra");
    layout->addWidget(zebra);
    auto *angle = slider("previewZebraAngle",QStringLiteral("Direzione"),-180,180,0);
    angle->setSuffix(QStringLiteral("°"));
    angle->setSingleStep(5);
    auto *frequency = slider("previewZebraFrequency",QStringLiteral("Densità"),1,80,12);
    note(QStringLiteral("Ruota la vista o le strisce per seguire i riflessi fra le facce."));
    rule();
    heading(QStringLiteral("Curvatura"));
    auto *lines = new QComboBox(box);
    lines->setObjectName("previewCurvature");
    lines->setAccessibleName(QStringLiteral("Curvatura in anteprima"));
    lines->addItems({QStringLiteral("Senza linee"), QStringLiteral("Linee di curvatura"), QStringLiteral("Pettini U/V")});
    layout->addWidget(lines);
    auto *density = slider("previewLineDensity",QStringLiteral("Linee"),1,16,5);
    density->setToolTip(QStringLiteral("Densità delle linee per ogni famiglia"));
    auto *scale = new QDoubleSpinBox(box);
    scale->setObjectName("previewCombScale");
    scale->setRange(0, 1e9);
    scale->setDecimals(2);
    scale->setPrefix(QStringLiteral("Scala  "));
    scale->setSuffix(QStringLiteral(" mm²"));
    scale->setSpecialValueText(QStringLiteral("Scala automatica"));
    scale->setKeyboardTracking(false);
    scale->setToolTip(QStringLiteral("Lunghezza dei denti = scala per curvatura. Zero per la scala automatica."));
    layout->addWidget(scale);
    auto *through = new QCheckBox(QStringLiteral("Mostra anche le linee nascoste"), box);
    through->setObjectName("previewLinesThrough");
    layout->addWidget(through);
    auto *legend = note({});
    auto *info = note({});
    info->setObjectName("previewInspectionInfo");
    rule();
    auto *reset = new QPushButton(QStringLiteral("Disattiva analisi"), box);
    reset->setObjectName("previewInspectionReset");
    reset->setAutoDefault(false);
    layout->addWidget(reset);
    note(QStringLiteral("L’analisi rimane visibile mentre modifichi i parametri e si chiude con il pannello."));
    layout->addStretch();
    const auto showOptions = [=] {
        const int mode = lines->currentIndex();
        scale->setVisible(mode == 2);
        through->setEnabled(mode != 0);
        info->setVisible(mode != 0);
        legend->setVisible(mode != 0);
        legend->setText(mode == 1
            ? QStringLiteral("Ciano e magenta seguono le due direzioni principali sulla superficie.")
            : QStringLiteral("I pettini mostrano la curvatura normale a U costante in ciano e a V costante in magenta."));
        reset->setEnabled(zebra->isChecked() || mode != 0);
    };
    showOptions();
    QObject::connect(reset, &QPushButton::clicked, box, [=] {
        zebra->setChecked(false);
        lines->setCurrentIndex(0);
    });
    const auto change = [=] {
        showOptions();
        ForgeCad::PreviewInspectionOptions options;
        options.zebra = zebra->isChecked();
        options.angle = float(angle->value() * (3.14159265358979323846 / 180.0));
        options.frequency = float(frequency->value());
        options.lines = ForgeCad::PreviewInspectionOptions::Lines(lines->currentIndex());
        options.density = density->value();
        options.through = through->isChecked();
        if (lines->currentIndex() == 2) options.scale = scale->value();
        viewport->setPreviewInspection(options, [label = QPointer<QLabel>(info)](const QString &message) {
            if (label) label->setText(message);
        });
    };
    QObject::connect(zebra, &QCheckBox::toggled, box, change);
    QObject::connect(lines, &QComboBox::currentIndexChanged, box, change);
    QObject::connect(through, &QCheckBox::toggled, box, change);
    for (auto *spin : {angle, frequency, density}) QObject::connect(spin, &QSpinBox::valueChanged, box, change);
    QObject::connect(scale, &QDoubleSpinBox::valueChanged, box, change);
}

PreviewScope::PreviewScope(CadViewport *target, QDialog &dialog, QFormLayout *form, int replacedIndex, QBoxLayout *outside )
        : viewport(target), index(replacedIndex) {
    if (!viewport) return;
    label = new FunctionMessage(QStringLiteral("in calcolo..."), &dialog);
    label->setObjectName(QStringLiteral("functionPreviewMessage"));
    if (outside) {
        auto *row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(new QLabel(QStringLiteral("Anteprima:"), row));
        layout->addWidget(label, 1);
        outside->addWidget(row);
    } else {
        form->addRow(QStringLiteral("Anteprima:"), label);
    }
    if (!outside && dialog.isVisible() && dynamic_cast<FunctionDialogPanel *>(&dialog))
        movePreviewMessageToFooter(dialog, form);
    viewport->setPreviewCallback([this](const QString &error) {
        setFunctionPreviewResult(label, error);
        if (finished) finished();
    });
}

void PreviewScope::request(const ExtrusionObject &definition) const {
    if (!viewport) return;
    label->setText(QStringLiteral("in calcolo..."));
    viewport->requestPreview(definition, index);
}

PreviewScope::~PreviewScope() {
    if (!viewport) return;
    viewport->setPreviewCallback({});
    viewport->closeFunctionPreview();
}

void connectReferenceList(QListWidget *list, QDialog &dialog, CadViewport *viewport,
                                 std::function<QVector<GeometryRef>(QListWidgetItem *)> references) {
    const auto highlight = [list, viewport, references] {
        QVector<GeometryRef> refs;
        if (list->isEnabled())
            for (QListWidgetItem *item : list->selectedItems()) refs += references(item);
        viewport->setReferenceListHighlight(list, refs);
    };
    QObject::connect(list, &QListWidget::itemSelectionChanged, &dialog, highlight);
    QObject::connect(list, &QListWidget::itemClicked, &dialog, [highlight](QListWidgetItem *) { highlight(); });
    QObject::connect(&dialog, &QDialog::finished, viewport, [viewport, list] { viewport->clearReferenceListHighlight(list); });
    QObject::connect(list, &QObject::destroyed, viewport, [viewport, list] { viewport->clearReferenceListHighlight(list); });
}

GeometryReferenceList::GeometryReferenceList(QDialog &dialog, CadViewport *viewport, const QString &name)
        : QListWidget(&dialog), viewport_(viewport) {
    setObjectName(name);
    setMinimumHeight(60);
    setMaximumHeight(120);
    setToolTip(QStringLiteral("Seleziona una voce per evidenziarla nella vista"));
    connectReferenceList(this, dialog, viewport, [this](QListWidgetItem *item) {
        const int index = row(item);
        return index >= 0 && index < refs_.size() ? QVector<GeometryRef>{refs_.at(index)} : QVector<GeometryRef>();
    });
}

void GeometryReferenceList::setReferences(const QVector<GeometryRef> &refs) {
    const bool highlighted = viewport_->referenceListHighlighted(this);
    const int oldRow = currentRow();
    const bool hasCurrent = oldRow >= 0 && oldRow < refs_.size();
    const GeometryRef previous = hasCurrent ? refs_.at(oldRow) : GeometryRef();
    QVector<GeometryRef> selected;
    for (QListWidgetItem *item : selectedItems()) {
        const int index = row(item);
        if (index >= 0 && index < refs_.size()) selected.append(refs_.at(index));
    }
    const QSignalBlocker blocker(this);
    refs_ = refs;
    clear();
    int current = -1;
    QVector<GeometryRef> highlights;
    for (int i = 0; i < refs.size(); ++i) {
        const GeometryRef &ref = refs.at(i);
        QString label = ForgeCad::geometryRefText(ref, viewport_->sketches(), viewport_->extrusions());
        if (ref.kind == 4 && ref.point.subshape >= 0) label += QStringLiteral(" — E%1").arg(ref.point.subshape);
        addItem(QStringLiteral("%1. %2").arg(i + 1).arg(label));
        if (hasCurrent && current < 0 && sameReference(previous, ref)) current = i;
        for (int j = 0; j < selected.size(); ++j)
            if (sameReference(selected.at(j), ref)) {
                item(i)->setSelected(true);
                selected.removeAt(j);
                highlights.append(ref);
                break;
            }
    }
    // Il riferimento corrente e la selezione sono stati indipendenti:
    // cambiare current non deve cancellare la selezione multipla ripristinata.
    setCurrentRow(current, QItemSelectionModel::NoUpdate);
    if (highlighted)
        viewport_->setReferenceListHighlight(this, isEnabled() ? highlights : QVector<GeometryRef>());

}

void GeometryReferenceList::setEdges(int body, const QVector<EdgePoint> &edges) {
    QVector<GeometryRef> refs;
    for (const EdgePoint &point : edges) {
        GeometryRef ref;
        ref.kind = point.role == kEdgePointFaceBoundary ? 5 : 4;
        ref.index = body;
        ref.point = point;
        refs.append(ref);
    }
    setReferences(refs);
}

void GeometryReferenceList::changeEvent(QEvent *event) {
    QListWidget::changeEvent(event);
    if (event->type() == QEvent::EnabledChange && !isEnabled()) viewport_->clearReferenceListHighlight(this);
}

void GeometryReferenceList::hideEvent(QHideEvent *event) {
    viewport_->clearReferenceListHighlight(this);
    QListWidget::hideEvent(event);
}

bool GeometryReferenceList::sameReference(const GeometryRef &a, const GeometryRef &b) {
    if (a.kind != b.kind || a.index != b.index || a.element != b.element
        || a.point.subshape != b.point.subshape || a.point.geometry != b.point.geometry || a.point.role != b.point.role) return false;
    // Un punto di appoggio diverso non cambia l'identita' della stessa
    // faccia/edge; i riferimenti a punti liberi richiedono invece le coordinate.
    if ((a.kind == 4 || a.kind == 5) && a.point.subshape >= 0) return true;
    return a.point.x == b.point.x && a.point.y == b.point.y && a.point.z == b.point.z;
}

BodyPicker::BodyPicker(QDialog &dialog, CadViewport *viewport, int replaced, const QVector<int> &candidates, QComboBox *combo,
               QListWidget *list )
        : viewport_(viewport), replaced_(replaced), candidates_(candidates), combo_(combo), list_(list) {
    button_ = new QPushButton(QStringLiteral("Dalla vista"), &dialog);
    configurePickStep(button_);
    button_->setToolTip(list ? QStringLiteral("Clicca i corpi nella vista per spuntarli o toglierli; Esc nella vista termina")
                             : QStringLiteral("Clicca una faccia del corpo nella vista"));
    QObject::connect(button_, &QPushButton::clicked, &dialog, [this] {
        if (active_) stop();
        else start();
        if (changed) changed();
    });
    if (combo_) QObject::connect(combo_, &QComboBox::currentIndexChanged, &dialog, [this] { waiting_ = false; });
    if (list_) QObject::connect(list_, &QListWidget::itemChanged, &dialog, [this] { waiting_ = false; });
    if (replaced_ >= 0 && combo_ && !combo_->isEnabled()) button_->setEnabled(false);
}

BodyPicker::~BodyPicker() {
    if (active_) viewport_->cancelReferencePick();
    if (installed_) viewport_->setReferencePickCallback(nullptr);
}

QWidget *BodyPicker::row(QWidget *field, Qt::Orientation orientation) const {
    auto *row = new QWidget(field->parentWidget());
    const bool vertical = orientation == Qt::Vertical;
    QBoxLayout *layout;
    if (vertical) layout = new QVBoxLayout(row);
    else layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    if (vertical) layout->addWidget(button_);
    layout->addWidget(field, 1);
    if (!vertical) layout->addWidget(button_, 0, list_ ? Qt::AlignTop : Qt::Alignment());
    return row;
}

bool BodyPicker::active() const { return active_; }

bool BodyPicker::waiting() const { return waiting_; }

void BodyPicker::acceptSketches(int start) {
    sketchStart_ = start;
    button_->setToolTip(QStringLiteral("Clicca una faccia del corpo o un'entita' dello schizzo nella vista"));
}

bool BodyPicker::handling() const { return handling_; }

QString BodyPicker::hint() const {
    return list_ ? QStringLiteral("Clicca i corpi nella vista (di nuovo per toglierli); Esc nella vista termina.")
                 : sketchStart_ >= 0 ? QStringLiteral("Clicca nella vista una faccia del corpo o un'entita' dello schizzo.")
                                     : QStringLiteral("Clicca nella vista una faccia del corpo.");
}

void BodyPicker::setActiveButtonText(const QString &text) {
    activeButtonText_ = text;
}

void BodyPicker::start(bool waiting ) {
    if (!button_->isEnabled()) return;
    if (starting) starting();  // la finestra lascia la sua scelta nella vista
    const int roles = sketchStart_ >= 0 ? ForgeCad::DatumRoleFace | ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine : ForgeCad::DatumRoleFace;
    const QString error = viewport_->beginReferencePick(roles, replaced_);
    active_ = error.isEmpty();
    waiting_ = active_ && waiting;
    button_->setChecked(active_);
    if (!activeButtonText_.isEmpty())
        button_->setText(active_ ? activeButtonText_ : QStringLiteral("Dalla vista"));
    if (!active_ && message) message(error, true);
}

void BodyPicker::stop() {
    if (active_) viewport_->cancelReferencePick();
    active_ = false;
    button_->setChecked(false);
    if (!activeButtonText_.isEmpty()) button_->setText(QStringLiteral("Dalla vista"));
}

bool BodyPicker::handle(bool picked, const GeometryRef &ref) {
    if (!active_) return false;
    if (!picked) {  // Esc nella vista
        stop();
        if (changed) changed();
        return true;
    }
    // Entita' (o punto) di uno schizzo, se l'elenco ha gli schizzi.
    const int sketchRow = sketchStart_ >= 0 && combo_ && (ref.kind == 6 || ref.kind == 7) && ref.index >= 0
        ? combo_->findData(ref.index) : -1;
    if (sketchRow >= 0 && sketchRow >= sketchStart_) {
        handling_ = true;
        waiting_ = false;
        combo_->setCurrentIndex(sketchRow);
        stop();
        handling_ = false;
        if (changed) changed();
        return true;
    }
    // Uno spigolo (con gli schizzi si scelgono anche le curve): il suo corpo.
    const int body = resolve ? resolve(ref) :
        (ref.kind == 5 || (sketchStart_ >= 0 && ref.kind == 4) ? resultBodyForPick(viewport_, candidates_, ref.index) : -1);
    handling_ = true;
    if (body < 0) {
        if (message) message(QStringLiteral("Quel corpo non si puo' usare qui (o non esiste in questo punto della storia)."), true);
    } else if (combo_) {
        waiting_ = false;
        combo_->setCurrentIndex(int(candidates_.indexOf(body)));
        stop();
    } else {
        waiting_ = false;
        for (int row = 0; row < list_->count(); ++row) {
            QListWidgetItem *item = list_->item(row);
            if (item->data(Qt::UserRole).toInt() == body && (item->flags() & Qt::ItemIsEnabled))
                item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
        }
    }
    handling_ = false;
    if (active_) start();  // l'elenco a spunte (o un corpo non valido): si continua
    if (changed) changed();
    return true;
}

void BodyPicker::install() {
    installed_ = true;
    viewport_->setReferencePickCallback([this](bool picked, GeometryRef ref) { handle(picked, ref); });
}

QString resultBodyLabel(CadViewport *viewport, int index, bool markHidden ) {
    const ExtrusionObject &body = viewport->extrusions().at(index);
    QString text = body.name;
    for (const ModelBody &model : viewport->modelBodies())
        if (model.id == body.modelBodyId) {
            text = model.name;
            if (!body.solid) text += QStringLiteral(" (superficie)");
            if (markHidden && !model.visible) text += QStringLiteral(" (nascosto)");
            return text;
        }
    if (!body.solid) text += QStringLiteral(" (superficie)");
    if (markHidden && !body.visible) text += QStringLiteral(" (nascosto)");
    return text;
}

QVector<int> operandBodies(CadViewport *viewport, int replaced, const QVector<int> &used,
                                  const std::function<bool(const ExtrusionObject &)> &accept) {
    const QVector<ExtrusionObject> &bodies = viewport->extrusions();
    QVector<int> indices;
    for (int index : viewport->resultBodiesBefore(replaced))
        if (accept(bodies.at(index))) indices.append(index);
    for (int index : used)
        if (index >= 0 && index < bodies.size() && (replaced < 0 || index < replaced) && !indices.contains(index) && bodies.at(index).forgeBody
            && accept(bodies.at(index)))
            indices.append(index);
    std::sort(indices.begin(), indices.end());
    return indices;
}

QVector<int> fillMergeBodyList(QListWidget *list, CadViewport *viewport, int replaced, const QVector<int> &used) {
    const auto solid = [](const ExtrusionObject &body) { return body.forgeBody && body.solid; };
    const QVector<int> indices = operandBodies(viewport, replaced, used, solid);
    for (int index : indices) {
        const bool chosen = used.contains(index);
        auto *item = new QListWidgetItem(resultBodyLabel(viewport, index, !chosen), list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(chosen ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, index);
    }
    return indices;
}

LoftSelectionDiagram::LoftSelectionDiagram(QWidget *parent ) : QWidget(parent) {
    setMinimumWidth(280);
    setFixedHeight(150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(QStringLiteral("1. Scegli e ordina le sezioni.  2. Aggiungi guide aperte che attraversano ogni sezione.  3. Regola la continuità alle estremità."));
}

void LoftSelectionDiagram::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    ForgeCad::Gui::paintOperationIllustration(painter, rect(), QStringLiteral("loft"));
}


SurfaceEndControls::SurfaceEndControls(QDialog &dialog, QFormLayout &form, CadViewport *viewport, int owner, ExtrusionObject &definition)
        : viewport_(viewport), owner_(owner), definition_(definition) {
    const QStringList modes{QStringLiteral("G0 — libero"), QStringLiteral("G1 — normale al profilo"),
                            QStringLiteral("G2 — normale, curvatura nulla"), QStringLiteral("G1 — tangente a facce adiacenti")};
    for (int side = 0; side < 2; ++side) {
        modes_[side] = new QComboBox(&dialog);
        modes_[side]->setObjectName(side == 0 ? QStringLiteral("surfaceStartContinuity") : QStringLiteral("surfaceEndContinuity"));
        modes_[side]->addItems(modes);
        if(dialog.objectName()==QStringLiteral("loftDialog"))modes_[side]->addItem(QStringLiteral("G1 — tangente a un piano"));
        modes_[side]->setCurrentIndex(qBound(0, side == 0 ? definition.loftStartContinuity : definition.loftEndContinuity, modes_[side]->count()-1));
        auto *influence = new ForgeCad::ExpressionSpinBox(&dialog);
        influence->setLengthMeasurement(false);
        influences_[side] = influence;
        influences_[side]->setRange(0.0, 100.0);
        influences_[side]->setSuffix(QStringLiteral(" %"));
        influences_[side]->setValue(100.0 * (side == 0 ? definition.loftStartInfluence : definition.loftEndInfluence));
        faces_[side] = new QLabel(&dialog);
        faces_[side]->setWordWrap(true);
        picks_[side] = new QPushButton(QStringLiteral("Scegli facce nella vista"), &dialog);
        picks_[side]->setObjectName(side == 0 ? QStringLiteral("surfaceStartFacesPick") : QStringLiteral("surfaceEndFacesPick"));
        configurePickStep(picks_[side], side ? QStringLiteral("Appoggio finale") : QStringLiteral("Appoggio iniziale"));
        auto *clear = new QPushButton(QStringLiteral("Azzera riferimenti"), &dialog);
        auto *row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(picks_[side]); layout->addWidget(clear);
        form.addRow(side == 0 ? QStringLiteral("Primo profilo:") : QStringLiteral("Ultimo profilo:"), modes_[side]);
        reverses_[side] = new QPushButton(QStringLiteral("Inverti normale"), &dialog);
        reverses_[side]->setObjectName(side == 0 ? QStringLiteral("surfaceStartReverse") : QStringLiteral("surfaceEndReverse"));
        reverses_[side]->setCheckable(true);
        reverses_[side]->setChecked(side == 0 ? definition.loftStartReverse : definition.loftEndReverse);
        reverses_[side]->setToolTip(QStringLiteral("Inverte il verso di uscita normale al profilo per G1/G2."));
        auto *conditionRow = new QWidget(&dialog);
        auto *conditionLayout = new QHBoxLayout(conditionRow);
        conditionLayout->setContentsMargins(0, 0, 0, 0);
        conditionLayout->addWidget(influences_[side], 1);
        conditionLayout->addWidget(reverses_[side]);
        form.addRow(QStringLiteral("Influenza e verso:"), conditionRow);
        form.addRow(QStringLiteral("Riferimento tangente:"), faces_[side]);
        form.addRow(row);
        QObject::connect(modes_[side], &QComboBox::currentIndexChanged, &dialog, [this] { sync(); });
        QObject::connect(influences_[side], &QDoubleSpinBox::valueChanged, &dialog, [this] { sync(); });
        QObject::connect(reverses_[side], &QPushButton::toggled, &dialog, [this] { sync(); });
        QObject::connect(picks_[side], &QPushButton::clicked, &dialog, [this, side] {
            if (active_ == side) stop(); else start(side);
            sync();
        });
        QObject::connect(clear, &QPushButton::clicked, &dialog, [this, side] { refs(side).clear(); sync(); });
    }
    status_ = new FunctionMessage(&dialog);
    form.addRow(status_);
    auto *note = new QLabel(QStringLiteral("Frecce azzurre per G1, ambra per G2. Indicano il verso dal profilo verso la superficie. "
                                          "La tangenza alle facce richiede che il profilo coincida con il loro bordo. "
                                          "Per la tangenza a un piano, la sezione deve appartenere al piano scelto. "
                                          "Con tangenza attiva i collegamenti tra i profili diventano curvi. "
                                          "Per G1 alle facce l'influenza regola la lunghezza della tangente."), &dialog);
    note->setWordWrap(true); form.addRow(note);
    sync();
}

SurfaceEndControls::~SurfaceEndControls() { viewport_->cancelReferencePick(); viewport_->setReferencePickCallback({}); viewport_->setReferenceMarks({}); }

void SurfaceEndControls::stop() {
    viewport_->cancelReferencePick();
    active_ = -1;
    for (QPushButton *pick : picks_) if (pick) pick->setChecked(false);
}

void SurfaceEndControls::copyTo(ExtrusionObject &d) const {
    d.loftStartContinuity = definition_.loftStartContinuity; d.loftEndContinuity = definition_.loftEndContinuity;
    d.loftStartInfluence = definition_.loftStartInfluence; d.loftEndInfluence = definition_.loftEndInfluence;
    d.loftStartFaces = definition_.loftStartFaces; d.loftEndFaces = definition_.loftEndFaces;
    d.loftStartReverse = definition_.loftStartReverse; d.loftEndReverse = definition_.loftEndReverse;
}

QVector<GeometryRef> &SurfaceEndControls::refs(int side) { return side == 0 ? definition_.loftStartFaces : definition_.loftEndFaces; }

void SurfaceEndControls::sync() {
    if (active_ >= 0) {
        const int previous = active_ == 0 ? definition_.loftStartContinuity : definition_.loftEndContinuity;
        if (modes_[active_]->currentIndex() != previous) {
            stop();
            viewport_->setReferencePickCallback({});
        }
    }
    definition_.loftStartContinuity = modes_[0]->currentIndex(); definition_.loftEndContinuity = modes_[1]->currentIndex();
    for (int side = 0; side < 2; ++side) {
        const bool plane=modes_[side]->currentIndex()==4;
        const bool contact = modes_[side]->currentIndex() >= 3;
        picks_[side]->setText(plane?QStringLiteral("Scegli piano nella vista"):QStringLiteral("Scegli facce nella vista"));
        influences_[side]->setMinimum(contact ? 1.0 : 0.0);
        influences_[side]->setEnabled(modes_[side]->currentIndex() > 0);
        reverses_[side]->setEnabled(modes_[side]->currentIndex() == 1 || modes_[side]->currentIndex() == 2);
        picks_[side]->setEnabled(contact); picks_[side]->setChecked(active_ == side);
        QStringList names;
        for (const auto &ref : refs(side)) names.append(ForgeCad::geometryRefText(ref, viewport_->sketches(), viewport_->extrusions()));
        faces_[side]->setText(names.isEmpty() ? QStringLiteral("nessun riferimento") : names.join(QStringLiteral(", ")));
    }
    definition_.loftStartInfluence = influences_[0]->value() / 100.0; definition_.loftEndInfluence = influences_[1]->value() / 100.0;
    definition_.loftStartReverse = reverses_[0]->isChecked(); definition_.loftEndReverse = reverses_[1]->isChecked();
    if (changed) changed();
}

void SurfaceEndControls::start(int side) {
    active_ = side;
    viewport_->setReferencePickCallback([this](bool picked, GeometryRef ref) {
        if (!picked || active_ < 0) { active_ = -1; sync(); return; }
        const bool plane=modes_[active_]->currentIndex()==4;
        if(plane) {
            ForgeCad::ResolvedRef resolved;QString error;
            if(!ForgeCad::resolveGeometryRef(ref,owner_<0?viewport_->extrusions().size():owner_,viewport_->sketches(),viewport_->extrusions(),resolved,&error)||!resolved.hasPlane) {
                status_->setText(error.isEmpty()?QStringLiteral("Scegli un piano o una faccia piana."):error);return;
            }
        } else if (ref.kind != 5) { status_->setText(QStringLiteral("Scegli una faccia.")); return; }
        auto &list = refs(active_);
        int existing = -1;
        for (int k = 0; k < list.size(); ++k)
            if (list[k].kind==ref.kind && list[k].index == ref.index && list[k].point.subshape == ref.point.subshape) existing = k;
        if (existing < 0) {if(plane)list.clear();list.append(ref);} else list.removeAt(existing);
        viewport_->setReferenceMarks(definition_.loftStartFaces + definition_.loftEndFaces);
        sync();
        if (active_ >= 0) viewport_->beginReferencePick(modes_[active_]->currentIndex()==4?ForgeCad::DatumRolePlane:ForgeCad::DatumRoleFace, owner_);
    });
    const QString error = viewport_->beginReferencePick(modes_[active_]->currentIndex()==4?ForgeCad::DatumRolePlane:ForgeCad::DatumRoleFace, owner_);
    status_->setText(error.isEmpty() ? QStringLiteral("Scegli il riferimento nella vista o nella storyboard; un secondo clic lo toglie. Esc termina la scelta.") : error);
    if (!error.isEmpty()) active_ = -1;
}

bool runModeless(QMainWindow *window, CadViewport *viewport, QDialog &dialog) {
    return runModeless(window, viewport, dialog, {});
}

bool runModeless(QMainWindow *window, CadViewport *viewport, QDialog &dialog, const std::function<void()> &onShown) {
    // I chiamanti mantengono picker/anteprime e cleanup sul proprio stack.
    // Un loop annidato in un altro documento ne ritarderebbe la distruzione:
    // finche' i runner sono sincroni, un solo workspace puo' eseguirli.
    struct RunnerState { QPointer<QMainWindow> window; QPointer<QDialog> dialog; };
    static RunnerState running;
    if (running.dialog && running.window && running.window != window) {
        viewport->cancelReferencePick();
        viewport->setReferencePickCallback({});
        viewport->setReferenceMarks({});
        viewport->setPreviewCallback({});
        viewport->clearPreview();
        dialog.reject();
        window->statusBar()->showMessage(QStringLiteral("Termina il comando aperto nell'altro documento prima di avviarne uno qui."), 8000);
        return false;
    }
    struct RestoreRunner {
        RunnerState &state;
        RunnerState previous;
        ~RestoreRunner() { state = previous; }
    } restore{running, running};
    running = {window, &dialog};
    // Le opzioni non incorporate (STL/OBJ) restano sopra la finestra madre
    // anche quando il viewport riceve il focus per ruotare la vista.
    if (dialog.isWindow()) dialog.setWindowFlag(Qt::Tool, true);
    dialog.setModal(false);
    const WindowLock lock(window, viewport, &dialog);
    return waitForPanel(dialog, onShown);
}

SketchViewUnlock::SketchViewUnlock(CadViewport *target) : viewport(target) { viewport->setSketchViewUnlocked(true); }

SketchViewUnlock::~SketchViewUnlock() { viewport->setSketchViewUnlocked(false); }

QString logicalBodyLabel(CadViewport *viewport, int index) {
    const ExtrusionObject &body = viewport->extrusions().at(index);
    QString text = body.name;
    for (const ModelBody &model : viewport->modelBodies())
        if (model.id == body.modelBodyId) {
            text = model.name;
            break;
        }
    if (!body.solid) text += QStringLiteral(" (superficie)");
    return text;
}

int resultBodyForPick(CadViewport *viewport, const QVector<int> &candidates, int picked) {
    if (candidates.contains(picked)) return picked;
    if (picked < 0 || picked >= viewport->extrusions().size()) return -1;
    const quint64 body = viewport->extrusions().at(picked).modelBodyId;
    for (int candidate : candidates)
        if (body && viewport->extrusions().at(candidate).modelBodyId == body) return candidate;
    return -1;
}

ThreadDiagram::ThreadDiagram(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("threadDiagram"));
    setMinimumSize(272, 204);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ThreadDiagram::setValues(bool internal, double pitch, double length, double hole, double tip, double diameter, bool through, bool fromBottom) {
    internal_ = internal;
    pitch_ = pitch;
    length_ = length;
    hole_ = hole;
    tip_ = tip;
    diameter_ = diameter;
    through_ = through;
    fromBottom_ = fromBottom;
    update();
}

void ThreadDiagram::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool light = palette().color(QPalette::Window).lightness() >= 128;
    const QColor ink = light ? QColor("#243e54") : QColor("#dfedf6");
    const QColor blue = light ? QColor("#006799") : QColor("#69cef5");
    const QColor gold = light ? QColor("#a04d00") : QColor("#ffb465");
    const QColor background = light ? QColor("#f5f9fc") : QColor("#14202c");
    const QColor steel = light ? QColor("#ccdeea") : QColor("#364c60");
    p.setPen(QPen(steel,1));
    p.setBrush(background);
    p.drawRoundedRect(rect().adjusted(1,1,-1,-1),8,8);
    const double scale = std::min(width()/320., height()/224.);
    p.translate((width()-320*scale)/2,(height()-224*scale)/2);
    p.scale(scale,scale);
    QFont font = p.font();
    font.setPixelSize(13);
    font.setWeight(QFont::DemiBold);
    p.setFont(font);
    const auto fmt = [&](double mm) { return ForgeCad::formatLength(mm,3,true,this); };
    const double cx = 139, r = 30, top = 36, bottom = 148;
    const double h = std::max(0.001,hole_);
    const double height = (bottom-top)*std::clamp(length_/h,0.,1.);
    const double threadStart = fromBottom_ ? bottom-height : top;
    const double threadEnd = fromBottom_ ? bottom : top+height;
    const bool open = through_ || tip_ <= 0;
    const double tip = internal_ && !open && tip_ < 180 ? 1/std::tan(tip_*std::acos(-1.)/360) : 0.;
    const double apex = bottom+std::min(40.,r*tip);
    QPainterPath section;
    if (internal_) {
        if (open) {
            section.addRect(QRectF(81,top,cx-r-81,bottom-top));
            section.addRect(QRectF(cx+r,top,197-cx-r,bottom-top));
        } else {
            section.moveTo(81,top); section.lineTo(cx-r,top); section.lineTo(cx-r,bottom);
            section.lineTo(cx,apex); section.lineTo(cx+r,bottom); section.lineTo(cx+r,top);
            section.lineTo(197,top); section.lineTo(197,191);
            section.lineTo(81,191); section.closeSubpath();
        }
    } else section.addRect(QRectF(cx-r,top,2*r,bottom-top));
    p.fillPath(section,steel);
    p.fillPath(section,QBrush(QColor(84,127,158,105),Qt::BDiagPattern));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink,1.4));
    p.drawPath(section);
    p.setPen(QPen(ink,0.8,Qt::DashDotLine));
    p.drawLine(QPointF(cx,26),QPointF(cx,192));
    const int teeth = std::clamp(int(std::min(15.,length_/std::max(.001,pitch_))),1,15);
    const double step = height/teeth;
    for (int sign : {-1,1}) {
        const double x = cx+sign*r;
        QPainterPath flank(QPointF(x,threadStart));
        for (int i=0; i<teeth; ++i) {
            flank.lineTo(x+sign*7,threadStart+step*(i+.5));
            flank.lineTo(x,threadStart+step*(i+1));
        }
        p.fillPath(flank,internal_ ? background : steel);
        p.setPen(QPen(gold,1.8));
        p.drawPath(flank);
    }
    const auto dimension = [&](double x,double start,double end,double from,const QColor &color,const QString &label) {
        p.setPen(QPen(color,1));
        for (double y : {start,end}) p.drawLine(QPointF(from,y),QPointF(x+(x<cx?-3:5),y));
        p.drawLine(QPointF(x,start),QPointF(x,end));
        const double a = std::min(6.,(end-start)/2);
        for (double sign : {-1.,1.}) {
            p.drawLine(QPointF(x,start),QPointF(x+sign*2,start+a));
            p.drawLine(QPointF(x,end),QPointF(x+sign*2,end-a));
        }
        p.save();
        p.translate(x-15,(top+bottom)/2);
        p.rotate(-90);
        p.drawText(QRectF(-73,-10,146,20),Qt::AlignCenter,label);
        p.restore();
    };
    dimension(53,threadStart,threadEnd,cx-r-9,gold,QStringLiteral("Filetto  ")+fmt(length_));
    dimension(246,top,bottom,cx+r+9,blue,(internal_ ? QStringLiteral("Foro  ") : QStringLiteral("Albero  "))+fmt(h));
    p.setPen(ink);
    p.drawText(QRectF(8,4,304,20),Qt::AlignCenter,QStringLiteral("Ø %1    ·    P %2").arg(fmt(diameter_),fmt(pitch_)));
    QString caption;
    if (internal_ && !open) {
        if (tip > 0) {
            p.setPen(QPen(blue,1.3));
            p.drawArc(QRectF(cx-15,apex-15,30,30),qRound((90-tip_/2)*16),qRound(tip_*16));
        }
        caption = QStringLiteral("Punta %1°    ·    Totale %2").arg(tip_,0,'g',5).arg(fmt(h+diameter_*tip/2));
    } else if (internal_) caption = through_ ? QStringLiteral("Foro passante") : QStringLiteral("Foro esistente");
    else caption = QStringLiteral("Filettatura esterna");
    p.setPen(blue);
    p.drawText(QRectF(5,197,310,21),Qt::AlignCenter,caption);
}

bool sameCurveRef(const GeometryRef &a, const GeometryRef &b) {
    if (a.kind != b.kind || a.index != b.index || a.element != b.element) return false;
    if (a.point.subshape >= 0 || b.point.subshape >= 0) return a.point.subshape == b.point.subshape;
    return std::hypot(a.point.x - b.point.x, std::hypot(a.point.y - b.point.y, a.point.z - b.point.z)) < 1e-9;
}

bool CurvePicker::sameFace(const GeometryRef &a, const GeometryRef &b) const {
    if (a.kind != 5 || b.kind != 5 || a.index != b.index) return false;
    if (a.index < 0 || a.index >= viewport->extrusions().size() || !viewport->extrusions().at(a.index).forgeBody) return false;
    const ForgeCad::Kernel::Body &body = *viewport->extrusions().at(a.index).forgeBody;
    const double far = std::numeric_limits<double>::max();
    return ForgeCad::resolveFaceReference(body, a.point, far) == ForgeCad::resolveFaceReference(body, b.point, far);
}

QVector<GeometryRef> CurvePicker::boundaryLoop(const GeometryRef &ref) const {
    QVector<GeometryRef> refs;
    if (!wholeLoop || !wholeLoop->isChecked() || ref.kind != 4) return refs;
    if (ref.index < 0 || ref.index >= viewport->extrusions().size()) return refs;
    const ExtrusionObject &body = viewport->extrusions().at(ref.index);
    if (!body.forgeBody) return refs;
    const ForgeCad::Kernel::EdgeId edge = ForgeCad::resolveEdgeReference(*body.forgeBody, ref.point, std::numeric_limits<double>::max());
    if (!edge.valid()) return refs;
    const QVector<EdgePoint> loop = ForgeCad::freeBoundaryLoop(*body.forgeBody, edge);
    if (loop.size() < 2) return refs;
    for (const EdgePoint &point : loop) {
        GeometryRef r = ref;
        r.point = point;
        refs.append(r);
    }
    return refs;
}

QString CurvePicker::text(const QVector<GeometryRef> &refs) const {
    if (refs.isEmpty()) return QStringLiteral("nessun tratto");
    QStringList names;
    for (const GeometryRef &ref : refs) names.append(ForgeCad::geometryRefText(ref, viewport->sketches(), viewport->extrusions()));
    if (names.size() > 3) return QStringLiteral("%1 tratti (%2, ...)").arg(names.size()).arg(names.mid(0, 2).join(QStringLiteral(", ")));
    return names.join(QStringLiteral(", "));
}

void CurvePicker::start(QVector<GeometryRef> *list) {
    active = list;
    const bool faces = list && list == faceList;
    const QString error = viewport->beginReferencePick(faces ? int(ForgeCad::DatumRoleFace) : ForgeCad::DatumRoleCurve | ForgeCad::DatumRoleLine, owner);
    if (!error.isEmpty()) {
        active = nullptr;
        status(error, true);
    } else if (faces) {
        status(QStringLiteral("Clicca le facce (di nuovo per toglierle); Esc nella vista termina."), false);
    } else {
        status(QStringLiteral("Clicca gli spigoli o le entita' degli schizzi (di nuovo per toglierli); Esc nella vista termina."), false);
    }
}

void CurvePicker::stop() {
    viewport->cancelReferencePick();
    active = nullptr;
}

void CurvePicker::install() {
    viewport->setReferencePickCallback([this](bool picked, GeometryRef ref) {
        if (!picked || !active) {
            active = nullptr;
            status(QString(), false);
            changed();
            return;
        }
        if (active == faceList) {
            if (ref.kind != 5) {
                status(QStringLiteral("Scegli una faccia di un corpo."), true);
            } else {
                int existing = -1;
                for (int k = 0; k < active->size(); ++k)
                    if (sameFace(active->at(k), ref)) existing = k;
                if (existing >= 0) active->remove(existing);
                else active->append(ref);
                status(QString(), false);
            }
            QVector<GeometryRef> *list = active;
            start(list);
            changed();
            return;
        }
        std::vector<ForgeCad::Kernel::PathSegment> pieces;
        QString reason;
        const int limit = owner < 0 ? int(viewport->extrusions().size()) : owner;
        if (!ForgeCad::geometryRefPath(ref, limit, viewport->sketches(), viewport->extrusions(), pieces, &reason)) {
            status(QStringLiteral("Non e' una curva limitata: %1.").arg(reason), true);
        } else {
            const auto find = [&](const GeometryRef &r) {
                for (int k = 0; k < active->size(); ++k)
                    if (sameCurveRef(active->at(k), r)) return k;
                return -1;
            };
            const QVector<GeometryRef> loop = boundaryLoop(ref);
            if (!loop.isEmpty()) {
                // Bordo libero intero: se lo spigolo c'era gia' si toglie tutto il loop.
                const bool remove = find(ref) >= 0;
                for (const GeometryRef &r : loop) {
                    const int existing = find(r);
                    if (remove && existing >= 0) active->remove(existing);
                    else if (!remove && existing < 0) active->append(r);
                }
            } else {
                const int existing = find(ref);
                if (existing >= 0) active->remove(existing);
                else active->append(ref);
            }
            status(QString(), false);
        }
        QVector<GeometryRef> *list = active;
        start(list);  // si continua a scegliere
        changed();
    });
}

FloatingPanel::FloatingPanel(QWidget *window, const QString &title, const QString &settingsKey, const QSize &defaultSize)
        : FunctionDialogPanel(window, false, settingsKey), settingsKey_(settingsKey), defaultSize_(defaultSize) {
    setHeaderVisible(false);
    auto *outer = new QVBoxLayout(this);
    // Area libera per la maniglia anche con il raggio massimo degli angoli.
    outer->setContentsMargins(1, 1, 1, 24);
    outer->setSpacing(0);
    header_ = new QWidget(this);
    header_->setObjectName(QStringLiteral("floatingPanelHeader"));
    header_->setCursor(Qt::SizeAllCursor);
    header_->setMinimumHeight(30);
    auto *headerLayout = new QHBoxLayout(header_);
    headerLayout->setContentsMargins(10, 2, 6, 2);
    headerLayout->setSpacing(3);
    auto *label = new QLabel(QStringLiteral("<b>%1</b>").arg(title.toHtmlEscaped()), header_);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    QFont heading = label->font(); heading.setPixelSize(15);
    label->setFont(heading);
    headerLayout->addWidget(label, 1);
    headerLayout->addWidget(createDockButton(header_));
    auto *close = new QToolButton(header_);
    close->setText(QStringLiteral("\u2715"));
    close->setFixedSize(22, 22);
    close->setAutoRaise(true);
    close->setCursor(Qt::ArrowCursor);
    close->setToolTip(QStringLiteral("Chiudi"));
    connect(close, &QToolButton::clicked, this, &QWidget::hide);
    headerLayout->addWidget(close);
    outer->addWidget(header_);
    content_ = new QWidget(this);
    outer->addWidget(content_, 1);
    header_->installEventFilter(this);
    hide();
}

QWidget *FloatingPanel::content() const { return content_; }

QRect FloatingPanel::initialPanelGeometry() const {
    const QRect stored = QSettings().value(settingsKey_).toRect();
    if (stored.isValid()) return stored;
    return QRect(QPoint(qMax(0, parentWidget()->width() - defaultSize_.width() - 16), 90), defaultSize_);
}

void FloatingPanel::storeManualSize() {
    FunctionDialogPanel::storeManualSize();
    store();
}

bool FloatingPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == header_) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                beginEmbeddedMove(mouse->globalPosition().toPoint());
                draggingHeader_ = true;
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && draggingHeader_) {
            updateEmbeddedMove(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && draggingHeader_) {
            endEmbeddedMove();
            draggingHeader_ = false;
            store();
            return true;
        }
    }
    return FunctionDialogPanel::eventFilter(watched, event);
}

void FloatingPanel::store() { QSettings().setValue(settingsKey_, QRect(pos(), preferredPanelSize())); }

DeleteKeyFilter::DeleteKeyFilter(QObject *parent, std::function<void()> action) : QObject(parent), action_(std::move(action)) {}

bool DeleteKeyFilter::eventFilter(QObject *watched, QEvent *event) {
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)
        && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Delete) {
        event->accept();
        if (event->type() == QEvent::KeyPress) action_();
        return event->type() == QEvent::KeyPress;
    }
    return QObject::eventFilter(watched, event);
}

bool DialogMover::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        QWidget *widget = qobject_cast<QWidget *>(watched);
        FunctionDialogPanel *panel = nullptr;
        for (QWidget *candidate = widget; candidate; candidate = candidate->parentWidget()) {
            panel = dynamic_cast<FunctionDialogPanel *>(candidate);
            if (panel) break;
        }
        if (panel && panel->isEmbedded()
            && (widget == panel || qobject_cast<QLabel *>(widget))) {
            panel->beginEmbeddedMove(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
            embeddedPanel_ = panel;
            return true;
        }
        auto *dialog = qobject_cast<QDialog *>(watched);
        if (dialog && dialog->isWindow() && dialog->windowHandle() && dialog->windowHandle()->startSystemMove()) return true;
    } else if (event->type() == QEvent::MouseMove && embeddedPanel_) {
        embeddedPanel_->updateEmbeddedMove(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease && embeddedPanel_) {
        embeddedPanel_->endEmbeddedMove();
        embeddedPanel_.clear();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

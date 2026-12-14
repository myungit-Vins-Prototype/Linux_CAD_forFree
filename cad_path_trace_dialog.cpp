#include "cad_icons.h"
#include "cad_path_trace_dialog.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace ForgeCad::Gui {
namespace {
class RenderImageView final : public QGraphicsView {
public:
    using QGraphicsView::QGraphicsView;

    void zoomBy(qreal factor) { setZoom(zoom_ * factor); }
    void resetZoom() { setZoom(1.0); }

protected:
    void wheelEvent(QWheelEvent *event) override {
        const int angle = event->angleDelta().y();
        if (angle == 0) {
            QGraphicsView::wheelEvent(event);
            return;
        }
        const QPoint cursor = event->position().toPoint();
        const QPointF anchor = mapToScene(cursor);
        zoomBy(std::pow(1.25, angle / 120.0));
        const QPoint offset = mapFromScene(anchor) - cursor;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() + offset.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() + offset.y());
        event->accept();
    }

private:
    void setZoom(qreal factor) {
        zoom_ = qBound(0.125, factor, 8.0);
        const qreal scale = zoom_ / devicePixelRatioF();
        setTransform(QTransform::fromScale(scale, scale));
        setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 1.0);
    }

    qreal zoom_ = 1.0;
};

void showRenderFullscreen(QWidget *parent, const QImage &image) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("pathTraceFullscreen"));
    dialog.setWindowTitle(QStringLiteral("Render a schermo intero"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *scene = new QGraphicsScene(&dialog);
    scene->addPixmap(QPixmap::fromImage(image));
    auto *view = new RenderImageView(scene, &dialog);
    view->setDragMode(QGraphicsView::ScrollHandDrag);
    view->setFrameShape(QFrame::NoFrame);
    layout->addWidget(view, 1);

    auto *controls = new QHBoxLayout;
    layout->addLayout(controls);
    controls->addStretch();
    auto *zoomOut = new QPushButton(QStringLiteral("−"), &dialog);
    auto *zoomActual = new QPushButton(QStringLiteral("1:1"), &dialog);
    auto *zoomIn = new QPushButton(QStringLiteral("+"), &dialog);
    auto *close = new QPushButton(QStringLiteral("Torna al render"), &dialog);
    zoomOut->setObjectName(QStringLiteral("pathTraceZoomOut"));
    zoomActual->setObjectName(QStringLiteral("pathTraceZoomActual"));
    zoomIn->setObjectName(QStringLiteral("pathTraceZoomIn"));
    zoomOut->setAccessibleName(QStringLiteral("Riduci zoom"));
    zoomActual->setAccessibleName(QStringLiteral("Dimensioni originali"));
    zoomIn->setAccessibleName(QStringLiteral("Aumenta zoom"));
    for (auto *button : {zoomOut, zoomActual, zoomIn, close}) controls->addWidget(button);
    controls->addStretch();
    QObject::connect(zoomOut, &QPushButton::clicked, view, [view] { view->zoomBy(1.0 / 1.25); });
    QObject::connect(zoomActual, &QPushButton::clicked, view, &RenderImageView::resetZoom);
    QObject::connect(zoomIn, &QPushButton::clicked, view, [view] { view->zoomBy(1.25); });
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.showFullScreen();
    view->resetZoom();
    dialog.exec();
}

void showPathTraceDialog(QWidget *owner, const PathTraceStep &step, bool oidnAvailable, bool oidnMetalAvailable) {
    QDialog dialog(owner->window());
    dialog.setObjectName(QStringLiteral("pathTraceDialog"));
    dialog.setWindowTitle(QStringLiteral("Render finale"));

    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    const PathTraceSettings defaults;
    QSettings preferences;
    preferences.beginGroup(QStringLiteral("interface/finalRender"));
    auto *mode = new QComboBox(&dialog);
    mode->setObjectName(QStringLiteral("pathTraceMode"));
    mode->addItem(QStringLiteral("Path tracing · Illuminazione globale"), int(TraceMode::Path));
    mode->addItem(QStringLiteral("Ray tracing · Luce diretta, riflessi e rifrazione"), int(TraceMode::Ray));
    const auto storedMode = preferences.value(mode->objectName(), int(defaults.mode)).toInt();
    mode->setCurrentIndex(qMax(0, mode->findData(storedMode)));
    form->addRow(QStringLiteral("Metodo"), mode);
    const auto spin = [&](const QString &label, const char *name, int min, int max, int value) {
        auto *box = new QSpinBox(&dialog);
        box->setObjectName(QString::fromLatin1(name));
        box->setRange(min, max);
        box->setValue(preferences.value(box->objectName(), value).toInt());
        box->setGroupSeparatorShown(true);
        form->addRow(label, box);
        return box;
    };
    auto *width = spin(QStringLiteral("Larghezza (px)"), "pathTraceWidth", 64, 4096, defaults.resolution.width());
    auto *height = spin(QStringLiteral("Altezza (px)"), "pathTraceHeight", 64, 4096, defaults.resolution.height());
    auto *samples = spin(QStringLiteral("Campioni per pixel"), "pathTraceSamples", 1, 4096, defaults.samples);
    auto *bounces = spin(QStringLiteral("Rimbalzi luce"), "pathTraceBounces", 1, 16, defaults.bounces);
    auto *caustics = spin(QStringLiteral("Caustiche"), "pathTraceCaustics", 0,
                          PathTraceSettings::maxCaustics, defaults.caustics);
    caustics->setSpecialValueText(QStringLiteral("Disattivate"));
    caustics->setSuffix(QStringLiteral(" %"));
    caustics->setToolTip(QStringLiteral("Luce concentrata dal vetro e dalle superfici lucide sui corpi e sul pavimento. "
                                        "100% usa la potenza delle lampade. La mappa viene calcolata sulla CPU."));
    auto *abbe = spin(QStringLiteral("Dispersione · Numero di Abbe"), "pathTraceAbbe", 0,
                      PathTraceSettings::maxAbbe, defaults.abbe);
    abbe->setSpecialValueText(QStringLiteral("Disattivata"));
    abbe->setToolTip(QStringLiteral("Nei solidi trasparenti un valore basso separa di più i colori. "
                                   "Per proiettare lo spettro sul pavimento attiva anche le caustiche."));
    auto *device = new QComboBox(&dialog);
    device->setObjectName(QStringLiteral("pathTraceHybrid"));
    device->addItem(QStringLiteral("GPU (bgfx)"), false);
    device->addItem(QStringLiteral("CPU + GPU (automatico)"), true);
    device->setCurrentIndex(device->findData(preferences.value(device->objectName(), defaults.hybrid).toBool()));
    form->addRow(QStringLiteral("Dispositivi di calcolo"), device);

    auto *tiling = new QComboBox(&dialog);
    tiling->setObjectName(QStringLiteral("pathTraceTiling"));
    tiling->addItem(QStringLiteral("Automatico"), false);
    tiling->addItem(QStringLiteral("Fisso"), true);
    tiling->setCurrentIndex(tiling->findData(preferences.value(tiling->objectName(), false).toBool()));

    auto *tileRows = new QSpinBox(&dialog);
    tileRows->setObjectName(QStringLiteral("pathTraceTileRows"));
    tileRows->setRange(PathTraceSettings::minTileRows, PathTraceSettings::maxTileRows);
    tileRows->setValue(preferences.value(tileRows->objectName(), 128).toInt());
    tileRows->setSingleStep(8);
    tileRows->setSuffix(QStringLiteral(" righe"));
    tileRows->setEnabled(tiling->currentData().toBool());
    QObject::connect(tiling, &QComboBox::currentIndexChanged, &dialog, [=] {
        tileRows->setEnabled(tiling->currentData().toBool());
    });
    auto *tileControls = new QHBoxLayout;
    tileControls->addWidget(tiling, 1);
    tileControls->addWidget(tileRows);
    form->addRow(QStringLiteral("Tiling GPU"), tileControls);

    auto *denoise = new QComboBox(&dialog);
    denoise->setObjectName(QStringLiteral("pathTraceDenoise"));
    denoise->addItem(QStringLiteral("Nessuno"), int(PathTraceDenoiser::None));
    denoise->addItem(QStringLiteral("bgfx (GPU)"), int(PathTraceDenoiser::Bgfx));
    if (oidnAvailable)
        denoise->addItem(QStringLiteral("Open Image Denoise (CPU)"), int(PathTraceDenoiser::Oidn));
    if (oidnMetalAvailable)
        denoise->addItem(QStringLiteral("Open Image Denoise (Metal)"), int(PathTraceDenoiser::OidnMetal));
    const int storedFilter = denoise->findData(preferences.value(denoise->objectName(), int(defaults.denoiser)).toInt());
    const int defaultFilter = denoise->findData(int(defaults.denoiser));
    denoise->setCurrentIndex(storedFilter >= 0 ? storedFilter : defaultFilter);
    form->addRow(QStringLiteral("Riduzione grana"), denoise);

    auto *image = new QLabel(QStringLiteral("Il render usa la scena e l’inquadratura correnti."), &dialog);
    image->setObjectName(QStringLiteral("pathTracePreview"));
    image->setAlignment(Qt::AlignCenter);
    image->setWordWrap(true);
    layout->addWidget(image, 1);
    auto *status = new QLabel(&dialog);
    status->setObjectName(QStringLiteral("pathTraceStatus"));
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *progress = new QProgressBar(&dialog);
    progress->setObjectName(QStringLiteral("pathTraceProgress"));
    progress->setRange(0, 100);
    progress->setValue(0);
    layout->addWidget(progress);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *start = buttons->addButton(QStringLiteral("Avvia render"), QDialogButtonBox::ActionRole);
    auto *stop = buttons->addButton(QStringLiteral("Interrompi"), QDialogButtonBox::ActionRole);
    auto *fullscreen = buttons->addButton(QStringLiteral("Schermo intero"), QDialogButtonBox::ActionRole);
    fullscreen->setObjectName(QStringLiteral("pathTraceFullscreenButton"));
    fullscreen->setEnabled(false);
    auto *save = buttons->addButton(QStringLiteral("Salva PNG…"), QDialogButtonBox::ActionRole);
    start->setObjectName(QStringLiteral("pathTraceStart"));
    stop->setObjectName(QStringLiteral("pathTraceStop"));
    save->setObjectName(QStringLiteral("pathTraceSave"));
    save->setEnabled(false);
    stop->setEnabled(false);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const QSize desktop = owner->screen()->availableGeometry().size();
    const QSize imageLimit(qMin(960, qRound(desktop.width() * .8)), qMin(600, qRound(desktop.height() * .55)));
    image->setMinimumSize(qMin(540, imageLimit.width()), qMin(qBound(120, desktop.height() - 500, 300), imageLimit.height()));
    QImage latest;
    bool finalImage = false;
    PathTraceSettings settings;
    QTimer timer;
    timer.setSingleShot(true);
    const auto setRunning = [&](bool running) {
        for (auto *box : {width, height, samples, bounces, caustics, abbe}) box->setEnabled(!running);
        mode->setEnabled(!running);
        denoise->setEnabled(!running);
        device->setEnabled(!running);
        tiling->setEnabled(!running);
        tileRows->setEnabled(!running && tiling->currentData().toBool());
        start->setEnabled(!running);
        stop->setEnabled(running);
        save->setEnabled(!running && !latest.isNull());
        fullscreen->setEnabled(!running && finalImage);
    };
    const auto consume = [&](const PathTraceProgress &result) {
        if (!result.error.isEmpty()) {
            status->setText(result.error);
            setRunning(false);
            return;
        }
        progress->setValue(result.percent);
        if (result.tuningTiles) {
            status->setText(settings.hybrid ? QStringLiteral("Calibrazione dei tasselli CPU e GPU…")
                                            : QStringLiteral("Misura della velocità dei tasselli…"));
        } else if (result.denoising) {
            if (settings.denoiser == PathTraceDenoiser::OidnMetal)
                status->setText(QStringLiteral("Open Image Denoise (Metal)…"));
            else
                status->setText(settings.denoiser == PathTraceDenoiser::Oidn
                    ? QStringLiteral("Open Image Denoise…") : QStringLiteral("Riduzione della grana…"));
        } else {
            auto text = QStringLiteral("%1 / %2 campioni per pixel").arg(result.samples).arg(settings.samples);
            if (result.cpuRows > 0) {
                const int cpuShare = qRound(10000.0 * result.cpuRows / settings.resolution.height());
                text += QStringLiteral(" · CPU %1% (%2 righe per tassello) · GPU %3% (%4 righe per tassello)")
                    .arg(cpuShare / 100.0, 0, 'f', 2).arg(result.cpuTileRows)
                    .arg((10000 - cpuShare) / 100.0, 0, 'f', 2).arg(result.tileRows);
            } else if (result.tileRows > 0) {
                text += QStringLiteral(" · tasselli da %1 righe").arg(result.tileRows);
            }
            status->setText(text);
        }
        if (!result.image.isNull()) {
            latest = result.image;
            const auto shown = latest.size().width() > imageLimit.width() || latest.size().height() > imageLimit.height()
                ? latest.scaled(imageLimit, Qt::KeepAspectRatio, Qt::SmoothTransformation) : latest;
            image->setPixmap(QPixmap::fromImage(shown));
        }
        if (result.finished) {
            finalImage = !latest.isNull();
            setRunning(false);
        } else timer.start(1);
    };
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] { consume(step(nullptr, false)); });
    QObject::connect(start, &QPushButton::clicked, &dialog, [&] {
        settings = {{width->value(), height->value()}, samples->value(), bounces->value(),
                    PathTraceDenoiser(denoise->currentData().toInt()),
                    tiling->currentData().toBool() ? tileRows->value() : 0, device->currentData().toBool(),
                    TraceMode(mode->currentData().toInt()), caustics->value(), abbe->value()};
        latest = {};
        finalImage = false;
        image->setText(QStringLiteral("Calcolo in corso…"));
        progress->setValue(0);
        setRunning(true);
        consume(step(&settings, false));
    });
    const auto cancel = [&] {
        if (!stop->isEnabled()) return;
        timer.stop();
        step(nullptr, true);
        status->setText(QStringLiteral("Render interrotto."));
        setRunning(false);
    };
    QObject::connect(stop, &QPushButton::clicked, &dialog, cancel);
    QObject::connect(&dialog, &QDialog::finished, &dialog, cancel);
    bool filterChanged = false;
    QObject::connect(denoise, &QComboBox::activated, &dialog, [&] { filterChanged = true; });
    QObject::connect(&dialog, &QDialog::finished, &dialog, [&] {
        for (auto *box : {width, height, samples, bounces, caustics, abbe, tileRows})
            preferences.setValue(box->objectName(), box->value());
        preferences.setValue(mode->objectName(), mode->currentData());
        preferences.setValue(tiling->objectName(), tiling->currentData());
        preferences.setValue(device->objectName(), device->currentData());
        if (storedFilter >= 0 || filterChanged) preferences.setValue(denoise->objectName(), denoise->currentData());
        preferences.sync();
    });
    QObject::connect(fullscreen, &QPushButton::clicked, &dialog, [&] {
        showRenderFullscreen(&dialog, latest);
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        QString path = QFileDialog::getSaveFileName(&dialog, QStringLiteral("Salva render"),
            QStringLiteral("render.png"), QStringLiteral("Immagine PNG (*.png)"));
        if (path.isEmpty()) return;
        if (!path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) path += QStringLiteral(".png");
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || !latest.save(&file, "PNG") || !file.commit())
            QMessageBox::warning(&dialog, QStringLiteral("Salva render"), QStringLiteral("Impossibile salvare il render PNG."));
    });
    dialog.exec();
}
} // namespace

void installPathTraceAction(QMenu *menu, QWidget *owner, PathTraceStep step, bool oidnAvailable, bool oidnMetalAvailable) {
    auto *action = menu->addAction(QStringLiteral("Render finale (ray tracing e path tracing)…"));
    action->setIcon(ForgeCad::commandIcon("renderFinal"));
    action->setObjectName(QStringLiteral("bgfxPathTraceAction"));
    action->setEnabled(bool(step));
    if (step)
        QObject::connect(action, &QAction::triggered, owner, [owner, step = std::move(step), oidnAvailable, oidnMetalAvailable] {
            showPathTraceDialog(owner, step, oidnAvailable, oidnMetalAvailable);
        });
    else
        action->setToolTip(QStringLiteral("Disponibile con un renderer bgfx attivo"));
}

} // namespace ForgeCad::Gui

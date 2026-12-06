#include "cad_path_trace_dialog.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace ForgeCad::Gui {
namespace {
void showPathTraceDialog(QWidget *owner, const PathTraceStep &step, bool oidnAvailable) {
    QDialog dialog(owner->window());
    dialog.setObjectName(QStringLiteral("pathTraceDialog"));
    dialog.setWindowTitle(QStringLiteral("Render finale — path tracing"));

    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    const PathTraceSettings defaults;
    const auto spin = [&](const QString &label, const char *name, int min, int max, int value) {
        auto *box = new QSpinBox(&dialog);
        box->setObjectName(QString::fromLatin1(name));
        box->setRange(min, max);
        box->setValue(value);
        box->setGroupSeparatorShown(true);
        form->addRow(label, box);
        return box;
    };
    auto *width = spin(QStringLiteral("Larghezza (px)"), "pathTraceWidth", 64, 4096, defaults.resolution.width());
    auto *height = spin(QStringLiteral("Altezza (px)"), "pathTraceHeight", 64, 4096, defaults.resolution.height());
    auto *samples = spin(QStringLiteral("Campioni per pixel"), "pathTraceSamples", 1, 4096, defaults.samples);
    auto *bounces = spin(QStringLiteral("Rimbalzi luce"), "pathTraceBounces", 1, 16, defaults.bounces);
    auto *tiling = new QComboBox(&dialog);
    tiling->setObjectName(QStringLiteral("pathTraceTiling"));
    tiling->addItem(QStringLiteral("Automatico"), false);
    tiling->addItem(QStringLiteral("Fisso"), true);

    auto *tileRows = new QSpinBox(&dialog);
    tileRows->setObjectName(QStringLiteral("pathTraceTileRows"));
    tileRows->setRange(PathTraceSettings::minTileRows, PathTraceSettings::maxTileRows);
    tileRows->setValue(128);
    tileRows->setSingleStep(8);
    tileRows->setSuffix(QStringLiteral(" righe"));
    tileRows->setEnabled(false);
    QObject::connect(tiling, &QComboBox::currentIndexChanged, &dialog, [=] {
        tileRows->setEnabled(tiling->currentData().toBool());
    });
    auto *tileControls = new QHBoxLayout;
    tileControls->addWidget(tiling, 1);
    tileControls->addWidget(tileRows);
    form->addRow(QStringLiteral("Tiling"), tileControls);

    auto *denoise = new QComboBox(&dialog);
    denoise->setObjectName(QStringLiteral("pathTraceDenoise"));
    denoise->addItem(QStringLiteral("Nessuno"), int(PathTraceDenoiser::None));
    denoise->addItem(QStringLiteral("bgfx (GPU)"), int(PathTraceDenoiser::Bgfx));
    if (oidnAvailable)
        denoise->addItem(QStringLiteral("Open Image Denoise (CPU)"), int(PathTraceDenoiser::Oidn));
    denoise->setCurrentIndex(denoise->findData(int(defaults.denoiser)));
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
    image->setMinimumSize(qMin(540, imageLimit.width()), qMin(300, imageLimit.height()));
    QImage latest;
    PathTraceSettings settings;
    QTimer timer;
    timer.setSingleShot(true);
    const auto setRunning = [&](bool running) {
        for (auto *box : {width, height, samples, bounces}) box->setEnabled(!running);
        denoise->setEnabled(!running);
        tiling->setEnabled(!running);
        tileRows->setEnabled(!running && tiling->currentData().toBool());
        start->setEnabled(!running);
        stop->setEnabled(running);
        save->setEnabled(!running && !latest.isNull());
    };
    const auto consume = [&](const PathTraceProgress &result) {
        if (!result.error.isEmpty()) {
            status->setText(result.error);
            setRunning(false);
            return;
        }
        progress->setValue(result.percent);
        if (result.tuningTiles) {
            status->setText(QStringLiteral("Misura della velocità dei tasselli…"));
        } else if (result.denoising) {
            status->setText(settings.denoiser == PathTraceDenoiser::Oidn
                ? QStringLiteral("Open Image Denoise…") : QStringLiteral("Riduzione della grana…"));
        } else {
            auto text = QStringLiteral("%1 / %2 campioni per pixel").arg(result.samples).arg(settings.samples);
            if (result.tileRows > 0) text += QStringLiteral(" · tasselli da %1 righe").arg(result.tileRows);
            status->setText(text);
        }
        if (!result.image.isNull()) {
            latest = result.image;
            const auto shown = latest.size().width() > imageLimit.width() || latest.size().height() > imageLimit.height()
                ? latest.scaled(imageLimit, Qt::KeepAspectRatio, Qt::SmoothTransformation) : latest;
            image->setPixmap(QPixmap::fromImage(shown));
        }
        if (result.finished) setRunning(false);
        else timer.start(1);
    };
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] { consume(step(nullptr, false)); });
    QObject::connect(start, &QPushButton::clicked, &dialog, [&] {
        settings = {{width->value(), height->value()}, samples->value(), bounces->value(),
                    PathTraceDenoiser(denoise->currentData().toInt()),
                    tiling->currentData().toBool() ? tileRows->value() : 0};
        latest = {};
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

void installPathTraceAction(QMenu *menu, QWidget *owner, PathTraceStep step, bool oidnAvailable) {
    auto *action = menu->addAction(QStringLiteral("Render finale (path tracing)…"));
    action->setObjectName(QStringLiteral("bgfxPathTraceAction"));
    action->setEnabled(bool(step));
    if (step)
        QObject::connect(action, &QAction::triggered, owner, [owner, step = std::move(step), oidnAvailable] {
            showPathTraceDialog(owner, step, oidnAvailable);
        });
    else
        action->setToolTip(QStringLiteral("Disponibile con un renderer bgfx attivo"));
}

} // namespace ForgeCad::Gui

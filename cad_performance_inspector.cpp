#include "cad_performance_inspector.h"
#include "cad_icons.h"
#include "cad_render_metrics.h"
#include "forgeCad2026_viewport.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QSysInfo>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace ForgeCad {
namespace {

constexpr std::int64_t idleThresholdUs = 2000000;

QString inputName(CameraInput input) {
    switch (input) {
    case CameraInput::Orbit: return QStringLiteral("Rotazione");
    case CameraInput::Zoom: return QStringLiteral("Zoom");
    default: return {};
    }
}

QString milliseconds(double us) {
    return us >= 0 ? QString::number(us / 1000., 'f', 2) + QStringLiteral(" ms") : QStringLiteral("—");
}

QString csvQuote(QString text) {
    return QStringLiteral("\"") + text.replace('"', QStringLiteral("\"\"")) + '"';
}

class FrameGraph final : public QWidget {
public:
    explicit FrameGraph(QWidget *parent) : QWidget(parent) { setMinimumHeight(170); }

    void setSamples(const std::vector<RenderSample> &samples) {
        const auto count = std::min<std::size_t>(samples.size(), 120);
        samples_.assign(samples.end() - count, samples.end());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), palette().base());
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF plot = rect().adjusted(45, 28, -12, -22);
        if (plot.isEmpty()) return;
        const QColor cpu(45, 160, 224), cadence(229, 151, 53), gpu(38, 173, 125);
        const auto interval = [](const RenderSample &s) {
            return s.input != CameraInput::None && s.idleBeforeInputUs < idleThresholdUs ? s.intervalUs : -1;
        };
        std::int64_t top = 16667;
        for (const auto &s : samples_) top = std::max({top, s.cpuUs, s.gpuCompletedUs, interval(s)});

        p.setPen(palette().mid().color());
        for (int i = 0; i <= 4; ++i) {
            const double y = plot.bottom() - i * plot.height() / 4.;
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        }
        p.setPen(palette().text().color());
        p.drawText(4, int(plot.top()) + 6, QString::number(top / 1000.) + QStringLiteral(" ms"));
        p.drawText(25, int(plot.bottom()), QStringLiteral("0"));
        const std::array<QString, 3> labels{QStringLiteral("CPU"), QStringLiteral("Cadenza camera"), QStringLiteral("GPU completata")};
        int x = int(plot.left());
        const std::array<QColor, 3> colors{cpu, cadence, gpu};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            p.setPen(colors[i]);
            p.drawLine(x, 14, x + 12, 14);
            p.setPen(palette().text().color());
            p.drawText(x + 16, 18, labels[i]);
            x += p.fontMetrics().horizontalAdvance(labels[i]) + 27;
        }
        const auto draw = [&](auto value, const QColor &color) {
            if (samples_.empty()) return;
            QPainterPath path;
            bool previous = false;
            p.setPen(QPen(color, 1.6));
            for (std::size_t n = 0; n < samples_.size(); ++n) {
                const auto us = value(samples_[n]);
                if (us < 0) { previous = false; continue; }
                const QPointF point(plot.left() + n * plot.width() / std::max<std::size_t>(1, samples_.size() - 1),
                                    plot.bottom() - us * plot.height() / top);
                if (previous) path.lineTo(point);
                else { path.moveTo(point); p.drawPoint(point); }
                previous = true;
            }
            p.drawPath(path);
        };
        draw([](const auto &s) { return s.cpuUs; }, cpu);
        draw(interval, cadence);
        draw([](const auto &s) { return s.gpuCompletedUs; }, gpu);
        p.setPen(palette().text().color());
        p.drawText(plot.adjusted(0, plot.height(), 0, 20), Qt::AlignRight | Qt::AlignVCenter,
                   QStringLiteral("Ultimi %1 frame registrati").arg(samples_.size()));
    }

private:
    std::vector<RenderSample> samples_;
};

void refreshMemory(QLabel &label, const std::optional<ViewportMemory> &memory) {
    if (!memory) {
        label.setText(QStringLiteral("Contatori di memoria disponibili dopo il primo frame Metal, Vulkan o Direct3D 11."));
        return;
    }
    const auto format = [](std::uint64_t bytes) {
        return QLocale().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeIecFormat);
    };
    QString text = QStringLiteral("Risorse della scheda (stima)\n\n"
        "Buffer delle mesh %1\nTexture scena, profondità e MSAA %2\n"
        "Texture sfocatura %3\nTexture di composizione Qt %4")
        .arg(format(memory->meshBytes), format(memory->sceneBytes),
             format(memory->blurBytes), format(memory->compositionBytes));
    if (memory->device) {
        const auto &device = *memory->device;
        using Kind = GraphicsMemoryBudget::Kind;
        const bool metal = device.kind == Kind::MetalUnified || device.kind == Kind::MetalDedicated;
        auto name = QStringLiteral("Metal · memoria GPU");
        if (device.kind == Kind::D3D11Local) name = QStringLiteral("Direct3D 11 · memoria locale");
        if (device.kind == Kind::D3D11Unified) name = QStringLiteral("Direct3D 11 · memoria unificata");
        if (device.kind == Kind::VulkanLocal) name = QStringLiteral("Vulkan · VRAM locale");
        if (device.kind == GraphicsMemoryBudget::Kind::MetalUnified)
            name = QStringLiteral("Metal · memoria unificata");
        text += QStringLiteral("\n\n%1\n%2 in uso · %3 %4")
            .arg(name, format(device.usedBytes), format(device.budgetBytes),
                 metal ? QStringLiteral("limite consigliato") : QStringLiteral("budget stimato"));
        if (device.availableSystemBytes)
            text += QStringLiteral("\nRAM disponibile condivisa con la CPU %1").arg(format(device.availableSystemBytes));
    } else {
        text += QStringLiteral("\n\nDati di memoria del dispositivo non disponibili.");
    }
    if (label.text() != text) label.setText(text);
}

void refreshOverview(QLabel &overview, const std::vector<RenderSample> &samples) {
    std::vector<std::int64_t> intervals;
    std::int64_t gpu = -1;
    for (const auto &s : samples) {
        if (s.input != CameraInput::None && s.idleBeforeInputUs < idleThresholdUs && s.intervalUs > 0)
            intervals.push_back(s.intervalUs);
        if (s.gpuCompletedUs >= 0) gpu = s.gpuCompletedUs;
    }
    if (samples.empty()) {
        overview.setText(QStringLiteral("Muovi la vista o modifica lo zoom per registrare i frame."));
        return;
    }
    const auto &s = samples.back();
    QString cadence = QStringLiteral("Cadenza camera in attesa di campioni");
    if (!intervals.empty()) {
        std::sort(intervals.begin(), intervals.end());
        const auto percentile = [&](double p) { return intervals[std::size_t(std::ceil(p * intervals.size())) - 1]; };
        const double mean = std::accumulate(intervals.begin(), intervals.end(), 0.) / intervals.size();
        cadence = QStringLiteral("%1 FPS · Media %2 · Mediana %3 · P95 %4 · P99 %5 · Max %6")
                      .arg(QString::number(1e6 / mean, 'f', 1), milliseconds(mean), milliseconds(percentile(.50)),
                           milliseconds(percentile(.95)), milliseconds(percentile(.99)), milliseconds(intervals.back()));
    }
    overview.setText(QStringLiteral("%1\nCPU %2 · GPU completata %3\nAcquisizione %4 · Submit %5 · Fine CPU → segnale %6")
                      .arg(cadence, milliseconds(s.cpuUs), milliseconds(gpu), milliseconds(s.acquireUs),
                           milliseconds(s.submitCallUs), milliseconds(s.imageToSignalUs)));
}

}

PerformanceContext performanceContext(const CadViewport &viewport, QString renderer, const QString &model) {
    return {std::move(renderer), model, qRound(viewport.width() * viewport.devicePixelRatioF()),
            qRound(viewport.height() * viewport.devicePixelRatioF()), viewport.antialiasing(), int(viewport.extrusions().size())};
}

bool savePerformanceTrace(const QString &path, const PerformanceContext &c, const std::vector<RenderSample> &samples,
                          std::uint64_t overwritten) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream out(&file);
    out << "# Qt " << qVersion() << ',' << csvQuote(QSysInfo::prettyProductName()) << ','
        << csvQuote(QGuiApplication::platformName()) << ',' << csvQuote(QSysInfo::currentCpuArchitecture()) << '\n'
        << "# renderer,model,width_px,height_px,msaa,body_records,overwritten_samples\n"
        << "# " << csvQuote(c.renderer) << ',' << csvQuote(c.model) << ',' << c.width << ',' << c.height << ','
        << c.samples << ',' << c.bodies << ',' << qulonglong(overwritten) << '\n'
        << "time_us,interval_us,cpu_us,image_to_signal_us,acquire_us,submit_call_us,gpu_completed_us,input,"
           "input_to_signal_us,idle_before_input_us,process_tessellations,mesh_hits,mesh_misses,vertex_buffers,"
           "index_buffers,retired_buffers,static_mesh_bytes,dynamic_vertex_bytes,draw_calls,submitted_triangles,pipeline_rebuilds\n";
    for (const auto &s : samples) {
        const auto &m = s.counters;
        out << s.timeUs << ',' << s.intervalUs << ',' << s.cpuUs << ',' << s.imageToSignalUs << ',' << s.acquireUs
            << ',' << s.submitCallUs << ',' << s.gpuCompletedUs << ',' << int(s.input) << ',' << s.inputToSignalUs << ','
            << s.idleBeforeInputUs << ',' << qulonglong(s.tessellations) << ',' << qulonglong(m.meshHits) << ','
            << qulonglong(m.meshMisses) << ',' << qulonglong(m.vertexBuffers) << ',' << qulonglong(m.indexBuffers) << ','
            << qulonglong(m.retiredBuffers) << ',' << qulonglong(m.staticMeshBytes) << ',' << qulonglong(m.dynamicVertexBytes)
            << ',' << qulonglong(m.drawCalls) << ',' << qulonglong(m.submittedTriangles) << ',' << qulonglong(m.pipelineRebuilds) << '\n';
    }
    out.flush();
    return out.status() == QTextStream::Ok && file.commit();
}

void addPerformanceInspector(QMainWindow &window, QMenu &menu, CadViewport &viewport,
                             std::function<QString()> renderer) {
    auto *action = menu.addAction(commandIcon(QStringLiteral("viewQuality")), QStringLiteral("Performance Inspector"));
    action->setIconVisibleInMenu(true);
    action->setObjectName(QStringLiteral("performanceInspectorAction"));
    QObject::connect(action, &QAction::triggered, &viewport,
                     [&window, &viewport, renderer = std::move(renderer), dock = QPointer<QDockWidget>{}]() mutable {
        if (dock) { dock->show(); dock->raise(); return; }
        dock = new QDockWidget(QStringLiteral("ForgeCAD Performance Inspector"), &window);
        dock->setObjectName(QStringLiteral("performanceInspector"));
        dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        auto *content = new QWidget(dock);
        auto *layout = new QVBoxLayout(content);
        auto *context = new QLabel(content);
        context->setWordWrap(true);
        layout->addWidget(context);
        auto *tabs = new QTabWidget(content);
        layout->addWidget(tabs, 1);
        auto *overviewTab = new QWidget(tabs);
        auto *overviewLayout = new QVBoxLayout(overviewTab);
        auto *overview = new QLabel(overviewTab);
        overview->setWordWrap(true);
        overviewLayout->addWidget(overview);
        auto *graph = new FrameGraph(overviewTab);
        overviewLayout->addWidget(graph, 1);
        tabs->addTab(overviewTab, QStringLiteral("Panoramica"));
        auto *buffers = new QLabel(tabs);
        buffers->setAlignment(Qt::AlignTop);
        buffers->setWordWrap(true);
        tabs->addTab(buffers, QStringLiteral("Mesh e buffer"));
        auto *memory = new QLabel(tabs);
        memory->setObjectName(QStringLiteral("performanceMemory"));
        memory->setAlignment(Qt::AlignTop);
        memory->setWordWrap(true);
        tabs->addTab(memory, QStringLiteral("Memoria"));
        auto *events = new QLabel(tabs);
        events->setAlignment(Qt::AlignTop);
        events->setWordWrap(true);
        tabs->addTab(events, QStringLiteral("Ripresa dopo inattività"));

        auto *buttons = new QHBoxLayout;
        auto *record = new QPushButton(QStringLiteral("Pausa"), content);
        auto *exportCsv = new QPushButton(QStringLiteral("Esporta CSV…"), content);
        buttons->addWidget(record);
        buttons->addStretch();
        buttons->addWidget(exportCsv);
        layout->addLayout(buttons);
        auto *timer = new QTimer(dock);
        timer->setInterval(250);
        auto &metrics = viewport.renderMetrics();
        const auto deviceContext = [&window, &viewport, renderer] { return performanceContext(viewport, renderer(), window.windowTitle()); };
        const auto refresh = [=, &metrics, &viewport] {
            const auto c = deviceContext();
            context->setText(QStringLiteral("%1  ·  %2 × %3 px  ·  MSAA %4×")
                             .arg(c.renderer).arg(c.width).arg(c.height).arg(qMax(1, c.samples)));
            const auto samples = metrics.snapshot();
            record->setText(metrics.running() ? QStringLiteral("Pausa") : QStringLiteral("Nuova registrazione"));
            exportCsv->setEnabled(!samples.empty());
            if (tabs->currentWidget() == memory) {
                refreshMemory(*memory, viewport.renderMemory());
            } else if (tabs->currentWidget() == overviewTab) {
                refreshOverview(*overview, samples);
                graph->setSamples(samples);
            } else if (tabs->currentWidget() == buffers) {
                if (samples.empty()) { buffers->setText(QStringLiteral("In attesa di frame.")); return; }
                const auto &s = samples.back();
                const auto &m = s.counters;
                buffers->setText(QStringLiteral("Ultimo frame\n\n"
                    "Draw call %1 · Triangoli di superficie inviati %2\n"
                    "Cache GPU: riusi %3 · mancanze %4\n"
                    "Buffer creati: vertici %5 · indici %6 · ritirati %7\n"
                    "Upload mesh %8 B · staging dinamico dei vertici %9 B\n"
                    "Tassellazioni avviate nel processo %10")
                    .arg(m.drawCalls).arg(m.submittedTriangles).arg(m.meshHits).arg(m.meshMisses)
                    .arg(m.vertexBuffers).arg(m.indexBuffers).arg(m.retiredBuffers).arg(m.staticMeshBytes)
                    .arg(m.dynamicVertexBytes).arg(s.tessellations));
            } else {
                QString text = QStringLiteral("Comando camera → segnale del backend dopo pause da 2 s.\n\n");
                int shown = 0;
                for (auto it = samples.rbegin(); it != samples.rend() && shown < 7; ++it) {
                    if (it->idleBeforeInputUs < idleThresholdUs) continue;
                    ++shown;
                    text += QStringLiteral("%1 dopo %2 s  ·  %3  ·  upload mesh %4 B  ·  tassellazioni %5\n")
                        .arg(inputName(it->input), QString::number(it->idleBeforeInputUs / 1e6, 'f', 2), milliseconds(it->inputToSignalUs))
                        .arg(it->counters.staticMeshBytes).arg(it->tessellations);
                }
                if (!shown) text += QStringLiteral("In attesa di una ripresa registrata.");
                events->setText(text);
            }
        };
        QObject::connect(timer, &QTimer::timeout, &viewport, refresh);
        QObject::connect(tabs, &QTabWidget::currentChanged, &viewport, refresh);
        QObject::connect(record, &QPushButton::clicked, &viewport, [&metrics, refresh] {
            if (metrics.running()) metrics.pause();
            else metrics.setEnabled(true);
            refresh();
        });
        QObject::connect(exportCsv, &QPushButton::clicked, &viewport, [dock, &metrics, deviceContext] {
            const auto path = QFileDialog::getSaveFileName(dock, QStringLiteral("Esporta sessione"), {}, QStringLiteral("CSV (*.csv)"));
            if (!path.isEmpty() && !savePerformanceTrace(path, deviceContext(), metrics.snapshot(), metrics.overwrittenSamples()))
                QMessageBox::warning(dock, QStringLiteral("Performance Inspector"), QStringLiteral("Salvataggio della sessione non riuscito."));
        });
        QObject::connect(dock, &QDockWidget::visibilityChanged, &viewport, [timer, &metrics, refresh](bool visible) {
            if (visible) { timer->start(); refresh(); }
            else { timer->stop(); metrics.pause(); }
        });
        dock->setWidget(content);
        window.addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->setFloating(true);
        dock->resize(680, 380);
        dock->show();
        metrics.setEnabled(true);
        refresh();
    });
}

}

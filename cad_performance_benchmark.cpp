#include "cad_performance_benchmark.h"
#include "cad_document_tabs.h"
#include "cad_performance_inspector.h"
#include "cad_widget_context.h"
#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_dialogs_common.h"
#include "forgeCad2026_viewport.h"

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTextStream>
#include <QThread>
#include <QWheelEvent>
#include <algorithm>
#include <chrono>
#include <vector>

namespace ForgeCad {
namespace {

template<class Done>
bool waitFor(int ms, Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) {
        // Gli input sintetici sono inviati direttamente al viewport. Gli
        // eventi reali restano in coda durante i gesti e le pause del banco.
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 5);
        QThread::msleep(1);
    }
    return done();
}

void idle(int ms) { waitFor(ms, [] { return false; }); }

struct Presentation {
    int idleMs = 0, repetition = 0;
    CameraInput gesture = CameraInput::None;
    qint64 inputUs = -1, signalUs = -1, intervalUs = -1;
};

int fail(const char *message) {
    QTextStream(stderr) << message << Qt::endl;
    return 2;
}

int exerciseViewport(DocumentTabsWindow &window, CadViewport *viewport, const QStringList &args,
                     const QString &renderer, const QString &mode, int repetitions) {
    auto &metrics = viewport->renderMetrics();
    if (mode == "light") metrics.setEnabled(true);
    if (mode == "inspector") {
        auto *action = window.findChild<QAction *>(QStringLiteral("performanceInspectorAction"));
        if (!action) return fail("Performance Inspector non disponibile.");
        action->trigger();
        if (!metrics.running()) return fail("Performance Inspector non attivo.");
        // Il pannello è flottante. Mantieni lo stesso viewport delle prove senza inspector.
        idle(350);
    }

    auto serial = viewport->renderedFrameSerial();
    const auto clockStart = RenderMetrics::Clock::now();
    const auto microseconds = [](RenderMetrics::Clock::duration elapsed) {
        return std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
    };
    const auto now = [&] { return microseconds(RenderMetrics::Clock::now() - clockStart); };
    std::vector<Presentation> timings;
    timings.reserve(2048);
    CameraInput gesture = CameraInput::None;
    int pauseMs = 0, repetition = 0;
    qint64 input = -1, lastSignal = -1;
    const auto connection = QObject::connect(viewport, &CadViewport::frameSwapped, &window, [&] {
        if (serial == viewport->renderedFrameSerial()) return;
        serial = viewport->renderedFrameSerial();
        const auto signal = now();
        if (gesture != CameraInput::None)
            timings.push_back({pauseMs, repetition, gesture, input, signal, lastSignal < 0 ? -1 : signal - lastSignal});
        lastSignal = signal;
        input = -1;
    });

    const QPointF center(viewport->width() * .52, viewport->height() * .58);
    QPointF position = center;
    const auto mouse = [&](QEvent::Type type, Qt::MouseButton changed, Qt::MouseButtons held) {
        QMouseEvent event(type, position, viewport->mapToGlobal(position), changed, held, Qt::NoModifier);
        QApplication::sendEvent(viewport, &event);
    };
    const auto move = [&](CameraInput kind, int step) {
        if (input < 0) input = now();
        if (kind == CameraInput::Orbit) {
            position += QPointF(step % 12 < 6 ? 7 : -7, step % 12 < 6 ? 3 : -3);
            mouse(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton);
        } else {
            QWheelEvent event(center, viewport->mapToGlobal(center), {}, {0, step % 12 < 6 ? 120 : -120},
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(viewport, &event);
        }
    };
    for (const auto kind : {CameraInput::Orbit, CameraInput::Zoom}) {
        for (const int delay : {0, 2000, 5000}) {
            if (kind == CameraInput::Orbit) {
                position = center;
                mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
                position += QPointF(12, 4);
                mouse(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton);
            }
            const int count = delay == 0 ? 1 : repetitions;
            for (int attempt = 1; attempt <= count; ++attempt) {
                if (delay) {
                    const auto pauseStart = now();
                    if (!waitFor(delay + 3000, [&] { return now() - qMax(pauseStart, lastSignal) >= delay * 1000; })) {
                        QTextStream(stderr) << "Pausa indeterminata, gesto " << int(kind) << ", " << delay
                                            << " ms, ripetizione " << attempt << Qt::endl;
                        return fail("Il viewport ha continuato a produrre frame durante la pausa.");
                    }
                } else idle(180);
                input = -1;
                gesture = kind;
                pauseMs = delay;
                repetition = attempt;
                for (int step = 0; step < (delay ? 12 : 180); ++step) {
                    move(kind, step);
                    idle(16);
                }
                idle(300);
                gesture = CameraInput::None;
            }
            if (kind == CameraInput::Orbit) mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
        }
    }
    QObject::disconnect(connection);
    metrics.pause();
    const auto context = performanceContext(*viewport, renderer, QFileInfo(args.at(2)).fileName());
    const auto path = args.at(3);
    const auto samples = metrics.snapshot();
    if (mode != "off" && samples.empty()) return fail("Nessun frame registrato nella sessione.");
    if (!savePerformanceTrace(path, context, samples, metrics.overwrittenSamples()))
        return fail("Errore di scrittura della traccia CSV.");
    QSaveFile events(path + QStringLiteral(".signals.csv"));
    if (!events.open(QIODevice::WriteOnly | QIODevice::Text)) return fail("Errore di apertura del CSV dei segnali.");
    QTextStream out(&events);
    out << "gesture,idle_target_ms,repetition,input_us,signal_us,interval_us\n";
    for (const auto &row : timings)
        out << int(row.gesture) << ',' << row.idleMs << ',' << row.repetition << ',' << row.inputUs
            << ',' << row.signalUs << ',' << row.intervalUs << '\n';
    out.flush();
    if (!events.commit()) return fail("Errore di scrittura del CSV dei segnali.");
    QTextStream(stdout) << "Clock monotono del banco (µs): " << microseconds(clockStart.time_since_epoch()) << Qt::endl;
    QTextStream(stdout) << renderer << " · " << context.bodies << " record · " << context.width << 'x' << context.height
                        << " · MSAA " << context.samples << " · " << timings.size() << " segnali · " << samples.size()
                        << " frame registrati" << Qt::endl;
    for (const auto kind : {CameraInput::Orbit, CameraInput::Zoom}) {
        const auto hasFrames = [&](int delay, int attempt) {
            return std::any_of(timings.cbegin(), timings.cend(), [&](const Presentation &event) {
                return event.gesture == kind && event.idleMs == delay
                    && event.repetition == attempt && event.inputUs >= 0;
            });
        };
        for (const int delay : {0, 2000, 5000}) {
            const int count = delay == 0 ? 1 : repetitions;
            for (int attempt = 1; attempt <= count; ++attempt) {
                if (hasFrames(delay, attempt)) continue;
                QTextStream(stderr) << "Frame mancante durante "
                                    << (kind == CameraInput::Orbit ? "rotazione" : "zoom")
                                    << " · pausa " << delay << " ms · ripetizione " << attempt << Qt::endl;
                return 2;
            }
        }
    }
    return 0;
}

// Misura usa il runner modeless dell'applicazione. Il callback riceve il
// pannello effettivamente aperto e lo chiude anche in caso di errore.
template<class Work>
int withMeasurePanel(CadViewport &viewport, QMainWindow &workspace, Work work) {
    int result = 2;
    bool shown = false;
    measureDialog(&workspace, &viewport, [&](FunctionDialogPanel &panel) {
        shown = true;
        const auto close = qScopeGuard([&panel] { panel.reject(); });
        if (!panel.isVisible() || !panel.isEmbedded()) {
            result = fail("Il comando Misura non ha un pannello incorporato visibile.");
            return;
        }
        viewport.setReferencePickCallback(nullptr);
        viewport.cancelReferencePick();
        // Posizione sulla geometria, a destra dell'origine dei gesti sintetici.
        if (!panel.dockSide() && !panel.fullHeight())
            panel.move(qRound(viewport.width() * .59), qRound(viewport.height() * .27));
        idle(500);
        result = work(panel);
    });
    return shown ? result : fail("Il comando Misura non ha aperto il pannello.");
}

QRect pixelRect(const QRect &logical, qreal scale) {
    return {qRound(logical.x() * scale), qRound(logical.y() * scale),
            qRound(logical.width() * scale), qRound(logical.height() * scale)};
}

int differentPixels(const QImage &a, const QImage &b, const QRect &area) {
    const QRect common = area.intersected(a.rect());
    int different = 0;
    for (int y = common.top(); y <= common.bottom(); ++y)
        for (int x = common.left(); x <= common.right(); ++x)
            if (a.pixel(x, y) != b.pixel(x, y)) ++different;
    return different;
}

// La scena nativa e il primo piano Qt sono superfici separate. Salva anche
// una composizione diagnostica a scritte e controlli sovrapposti.
bool savePanelEvidence(const QString &path, const QImage &scene, qreal scale, QWidget &ribbon, QWidget &panel) {
    if (!scene.save(path)) return false;
    QImage composed = scene.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    composed.setDevicePixelRatio(scale);
    QPainter painter(&composed);
    // La maschera del ribbon è un effetto Qt in coordinate del suo widget.
    // Acquisiscilo all'origine prima di sovrapporlo alla scena nativa.
    for (QWidget *overlay : {&ribbon, &panel})
        painter.drawPixmap(overlay->pos(), overlay->grab());
    painter.end();
    return composed.save(path + QStringLiteral(".ui.png"));
}

template<class Work>
int benchmarkWithPanel(CadViewport &viewport, const QString &shot, Work work) {
    auto *workspace = qobject_cast<QMainWindow *>(documentWorkspaceWidget(&viewport));
    auto *ribbon = viewport.findChild<QWidget *>(QStringLiteral("experimentalRibbon"));
    if (!ribbon || !ribbon->isVisible()) return fail("Ribbon non visibile nel profilo con pannello.");
    if (!workspace) return fail("Finestra del documento 3D non disponibile per Misura.");
    const QImage reference = viewport.grabFramebuffer();
    if (reference.isNull()) return fail("Impossibile acquisire il viewport prima di aprire Misura.");
    QRect panelGeometry;
    int blur = 0, opacity = 0, radius = 0;
    int changedOpen = 0;
    const qreal scale = viewport.devicePixelRatioF();
    const int check = withMeasurePanel(viewport, *workspace, [&](FunctionDialogPanel &panel) {
        blur = panel.backdropBlur();
        opacity = panel.panelOpacity();
        radius = panel.cornerRadius();
        if (!viewport.gpuGlassAvailable() || blur <= 0 || opacity >= 100)
            return fail("Il pannello Misura non ha uno sfondo sfocato sulla GPU.");
        panelGeometry = panel.geometry();
        const QImage open = viewport.grabFramebuffer();
        if (open.size() != reference.size()) return fail("Dimensioni del viewport cambiate aprendo Misura.");
        changedOpen = differentPixels(reference, open, pixelRect(panelGeometry, scale));
        if (changedOpen == 0) return fail("La sfocatura di Misura non ha modificato i pixel del fondale.");
        if (!shot.isEmpty() && !savePanelEvidence(shot, open, scale, *ribbon, panel))
            return fail("Impossibile salvare la cattura del pannello Misura.");
        return 0;
    });
    if (check) return check;
    idle(500);
    const QImage closed = viewport.grabFramebuffer();
    if (closed.size() != reference.size()) return fail("Dimensioni del viewport cambiate chiudendo Misura.");
    const auto changedClosed = differentPixels(reference, closed, pixelRect(panelGeometry, scale));
    if (!shot.isEmpty() && (!reference.save(shot + QStringLiteral(".reference.png"))
                           || !closed.save(shot + QStringLiteral(".closed.png"))))
        return fail("Impossibile salvare il controllo del fondale dopo la chiusura.");
    QTextStream(stdout) << "Misura · pannello (" << panelGeometry.x() << ',' << panelGeometry.y() << ") "
                        << panelGeometry.width() << 'x' << panelGeometry.height() << " px logici · ribbon "
                        << ribbon->width() << 'x' << ribbon->height() << " · blur " << blur
                        << " · opacità " << opacity << "% · raggio " << radius << " · " << changedOpen
                        << " pixel modificati su apertura · " << changedClosed << " pixel diversi dopo chiusura"
                        << Qt::endl;
    return withMeasurePanel(viewport, *workspace, [&](FunctionDialogPanel &panel) {
        if (!ribbon->isVisible() || panel.geometry() != panelGeometry || !viewport.gpuGlassAvailable())
            return fail("Il profilo grafico di Misura è cambiato prima dell’acquisizione.");
        return work();
    });
}

}

int runPerformanceBenchmark(const QStringList &args) {
    const auto mode = args.value(4, QStringLiteral("light"));
    const auto panel = qgetenv("FORGECAD_BENCH_RENDER_PANEL");
    if (!panel.isEmpty() && panel != "measure") return fail("Profilo pannello sconosciuto. Usare measure.");
    bool parsed = false;
    const int repetitions = args.value(5, QStringLiteral("3")).toInt(&parsed);
    if (args.size() < 4 || args.size() > 6 || !parsed || repetitions < 1 || repetitions > 20
        || (mode != "off" && mode != "light" && mode != "inspector"))
        return fail("Uso: forgecad --benchmark-renderer modello.prt percorso.csv [off|light|inspector] [ripetizioni]");

    DocumentTabsWindow window;
    // Completa il caricamento prima di esporre la superficie di prova.
    // Il caricamento sincrono può far scadere il callback Wayland iniziale.
    window.newModel();
    if (!window.openPath(args.at(2))) return fail("Impossibile aprire il modello di prova.");
    window.showMaximized();
    CadViewport *viewport = nullptr;
    if (!waitFor(5000, [&] {
        for (auto *candidate : window.findChildren<CadViewport *>())
            if (candidate->isVisible() && (!viewport || candidate->width() > viewport->width())) viewport = candidate;
        return viewport != nullptr;
    })) return fail("Nessun viewport visibile per il benchmark.");
    const auto initialSerial = viewport->renderedFrameSerial();
    bool presented = false;
    const auto presentation = QObject::connect(viewport, &CadViewport::frameSwapped, &window, [&] {
        presented = viewport->renderedFrameSerial() != initialSerial;
    });
    viewport->update();
    const bool ready = waitFor(30000, [&] { return viewport->isValid() && presented; });
    QObject::disconnect(presentation);
    if (!ready) return fail("Il viewport non ha presentato un frame dopo l’apertura.");
    viewport->setAntialiasing(8);
    viewport->setWheelZoomEnabled(true);
    viewport->setReferencePlanesVisible(false);
    viewport->setViewPreset(4);
    viewport->fitAll();
    idle(2300);

    const auto requested = qgetenv("FORGECAD_RENDERER").trimmed().toLower();
    if (!requested.isEmpty() && requested != "auto" && requested != "opengl" && viewport->context())
        return fail("Il backend sperimentale è ricaduto su OpenGL diretto.");
    if (viewport->antialiasing() != 8) return fail("Il viewport non ha attivato MSAA 8×.");
    QString renderer;
    for (const auto *status : window.findChildren<QLabel *>(QStringLiteral("gpuStatus")))
        if (status->isVisible()) { renderer = status->text(); break; }
    if (renderer.isEmpty()) return fail("Impossibile identificare il backend nel footer.");
    if (requested == "bgfx" && !renderer.contains(QStringLiteral("bgfx OpenGL")))
        return fail("Il backend attivo non è bgfx/OpenGL.");
    if (requested == "bgfx-vulkan" && !renderer.contains(QStringLiteral("bgfx Vulkan")))
        return fail("Il backend attivo non è bgfx/Vulkan.");
    const auto expectedDevice = qEnvironmentVariable("FORGECAD_BENCH_RENDER_DEVICE");
    if (!expectedDevice.isEmpty() && !renderer.contains(expectedDevice, Qt::CaseInsensitive))
        return fail("Il backend ha selezionato un adattatore diverso da quello richiesto.");
    const auto shot = qEnvironmentVariable("FORGECAD_BENCH_RENDER_SCREENSHOT");
    if (requested == "vulkan-direct" && !renderer.contains(QStringLiteral("Vulkan diretto")))
        return fail("Il backend attivo non è Vulkan diretto.");

    const auto run = [&] { return exerciseViewport(window, viewport, args, renderer, mode, repetitions); };
    if (panel == "measure") return benchmarkWithPanel(*viewport, shot, run);
    if (!shot.isEmpty() && !viewport->grabFramebuffer().save(shot))
        return fail("Impossibile acquisire un'immagine del viewport di prova.");
    return run();
}

}

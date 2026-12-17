#include "cad_bgfx_startup.h"
#include "cad_bgfx_viewport.h"
#include "cad_render_metrics.h"

#include <QApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTextStream>
#include <QWidget>

namespace ForgeCad::Gui {
namespace {
constexpr char rendererProperty[] = "forgecadSelectedRenderer";
constexpr char primeOffload[] = "__NV_PRIME_RENDER_OFFLOAD";
constexpr char optimusFilter[] = "__VK_LAYER_NV_optimus";
constexpr char vulkanDriverFilter[] = "VK_LOADER_DRIVERS_SELECT";

QByteArray preferredRenderer() {
#if defined(FORGECAD_HAS_BGFX_METAL) || defined(FORGECAD_HAS_BGFX_VULKAN) || defined(FORGECAD_HAS_BGFX_D3D11)
    const auto platform = QGuiApplication::platformName();
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
    if (platform == QStringLiteral("cocoa")) return QByteArrayLiteral("bgfx-metal");
#endif
#ifdef FORGECAD_HAS_BGFX_VULKAN
    if (platform == QStringLiteral("xcb") || platform.startsWith(QStringLiteral("wayland")))
        return QByteArrayLiteral("bgfx-vulkan");
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
    if (platform == QStringLiteral("windows")) return QByteArrayLiteral("bgfx-d3d11");
#endif
    return {};
}

int probe(const QByteArray &request, bool requireNvidia) {
    // Anche la sonda usa la scena, gli shader e la composizione reali.
    // Una sua inizializzazione fallita lascia integro il processo della UI.
    RenderMetrics metrics;
    QString device;
    QWidget host;
    auto *widget = BgfxViewport::create(request, [] { return true; }, [] { return ViewportFrame{}; },
        [&device](const QString &description) { device = description; }, [] {}, metrics, &host, requireNvidia);
    auto *viewport = dynamic_cast<BgfxViewport *>(widget);
    if (!viewport) return 2;
    widget->resize(32, 32);
    const auto image = viewport->capture();
    if (!viewport->ready() || image.isNull() || device.isEmpty()) return 2;
    const auto pixel = image.pixelColor(image.width() / 2, image.height() / 2);
    if (!pixel.alpha() || pixel.lightness() == 0) return 2;
    QTextStream(stdout) << device << Qt::endl;
    return 0;
}
}

QByteArray effectiveRendererRequest() {
    const auto selected = qApp->property(rendererProperty);
    return selected.isValid() ? selected.toByteArray() : qgetenv("FORGECAD_RENDERER").trimmed().toLower();
}

bool preferNvidiaRenderer() {
    if (qApp->property("forgecadNvidiaD3D11").toBool()) return true;
    const auto request = qgetenv("FORGECAD_RENDERER").trimmed().toLower();
    return (request.isEmpty() || request == "auto") && effectiveRendererRequest() == "bgfx-vulkan";
}

std::optional<int> configureBgfxStartup(const QStringList &arguments) {
    if (arguments.value(1) == QStringLiteral("--probe-bgfx-renderer"))
        return probe(arguments.value(2).toLatin1(), arguments.value(3) == QStringLiteral("nvidia"));

    const auto request = effectiveRendererRequest();
    const bool automatic = request.isEmpty() || request == "auto";
    if (!automatic && request != "bgfx-metal" && request != "bgfx-vulkan" && request != "bgfx-d3d11")
        return std::nullopt;

    const auto candidate = preferredRenderer();
    if (candidate.isEmpty() || (!automatic && candidate != request)) {
        qApp->setProperty(rendererProperty, QByteArrayLiteral("opengl"));
        if (!automatic) qWarning("ForgeCAD: renderer bgfx richiesto non disponibile. Avvio con OpenGL.");
        return std::nullopt;
    }

    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QGuiApplication::platformName());
    const bool requireNvidia = automatic && candidate == "bgfx-vulkan";
    if (requireNvidia) {
        if (!environment.contains(QLatin1String(primeOffload)))
            environment.insert(QLatin1String(primeOffload), QStringLiteral("1"));
        if (!environment.contains(QLatin1String(optimusFilter)))
            environment.insert(QLatin1String(optimusFilter), QStringLiteral("NVIDIA_only"));
        // Seleziona il driver NVIDIA nelle sessioni ibride e rispetta
        // eventuali ICD richiesti esplicitamente dall'utente.
        if (!environment.contains(QLatin1String(vulkanDriverFilter))
            && !environment.contains(QStringLiteral("VK_DRIVER_FILES"))
            && !environment.contains(QStringLiteral("VK_ICD_FILENAMES"))
            && !environment.contains(QStringLiteral("VK_ADD_DRIVER_FILES"))) {
            environment.insert(QLatin1String(vulkanDriverFilter), QStringLiteral("*nvidia*"));
        }
    }

    QByteArray detected;
    const auto tryDevice = [&](bool nvidia) {
        QProcess child;
        child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),
            {QStringLiteral("--probe-bgfx-renderer"), QString::fromLatin1(candidate),
             nvidia ? QStringLiteral("nvidia") : QString()});
        if (!child.waitForStarted(2000) || !child.waitForFinished(6000)
            || child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0) {
            if (child.state() != QProcess::NotRunning) {
                child.kill();
                child.waitForFinished(1000);
            }
            return false;
        }
        detected = child.readAllStandardOutput().trimmed();
        return true;
    };
    // Nei portatili ibridi prova la dedicata prima dell'adattatore predefinito.
    const bool nvidiaD3D = automatic && candidate == "bgfx-d3d11" && tryDevice(true);
    qApp->setProperty("forgecadNvidiaD3D11", nvidiaD3D);
    if (!nvidiaD3D && !tryDevice(requireNvidia)) {
        qApp->setProperty(rendererProperty, QByteArrayLiteral("opengl"));
        qWarning("ForgeCAD: verifica %s non riuscita. Avvio con OpenGL.", candidate.constData());
        return std::nullopt;
    }

    if (requireNvidia) {
        qputenv(primeOffload, environment.value(QLatin1String(primeOffload)).toLatin1());
        qputenv(optimusFilter, environment.value(QLatin1String(optimusFilter)).toLatin1());
        if (environment.contains(QLatin1String(vulkanDriverFilter)))
            qputenv(vulkanDriverFilter, environment.value(QLatin1String(vulkanDriverFilter)).toLatin1());
    }
    qApp->setProperty(rendererProperty, candidate);
    qInfo().noquote() << QStringLiteral("ForgeCAD: %1").arg(QString::fromUtf8(detected));
    return std::nullopt;
}

}

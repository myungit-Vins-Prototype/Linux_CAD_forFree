#include "cad_path_trace_oidn.h"
#include "cad_path_trace_dialog.h"

#ifdef FORGECAD_HAS_OIDN
#include <OpenImageDenoise/oidn.hpp>
#include <QScopeGuard>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <optional>

namespace {
using namespace ForgeCad::Gui;

std::optional<oidn::DeviceType> oidnDeviceType(PathTraceDenoiser denoiser) {
    if (denoiser == PathTraceDenoiser::Oidn) return oidn::DeviceType::CPU;
#if defined(FORGECAD_HAS_BGFX_METAL) && OIDN_VERSION >= 20200
    if (denoiser == PathTraceDenoiser::OidnMetal) return oidn::DeviceType::Metal;
#endif
    return std::nullopt;
}

bool reportOidnError(PathTraceOidnJob &job, oidn::DeviceRef &device) {
    const char *message = nullptr;
    const auto error = device ? device.getError(message) : oidn::getError(message);
    if (error == oidn::Error::None && device) return false;
    job.error = QStringLiteral("Open Image Denoise: %1").arg(
        message ? QString::fromUtf8(message) : QStringLiteral("dispositivo non disponibile"));
    return true;
}

void filterOidn(PathTraceOidnJob &job, PathTraceDenoiser denoiser, QSize size, int samples,
                PathTraceHdrLayers &layers) {
    const auto canceled = [&] { return job.canceled.load(std::memory_order_relaxed); };
    if (canceled()) return;
    const auto type = oidnDeviceType(denoiser);
    if (!type) {
        job.error = QStringLiteral("Dispositivo Open Image Denoise non incluso in questa build.");
        return;
    }
    const bool useDeviceBuffers = denoiser == PathTraceDenoiser::OidnMetal;
    auto device = oidn::newDevice(*type);
    if (device) device.commit();
    if (reportOidnError(job, device)) return;

    const float weight = 1.f / float(samples);
    for (size_t layer = 0; layer < layers.size(); ++layer) {
        for (auto &pixel : layers[layer]) {
            for (size_t channel = 0; channel < 3; ++channel) {
                const float value = pixel[channel] * weight;
                pixel[channel] = !std::isfinite(value) ? 0.f
                    : layer == 0 ? std::max(0.f, value) : std::clamp(value, layer == 1 ? 0.f : -1.f, 1.f);
            }
        }
        if (canceled()) return;
    }

    // Use OIDN allocations for Metal. The readback vectors are ordinary host memory.
    std::array<oidn::BufferRef, 3> deviceLayers;
    const size_t layerBytes = layers.front().size() * sizeof(PathTraceHdrPixel);
    if (useDeviceBuffers) {
        for (size_t layer = 0; layer < layers.size(); ++layer) {
            deviceLayers[layer] = device.newBuffer(layerBytes, oidn::Storage::Host);
            if (reportOidnError(job, device) || canceled()) return;
            deviceLayers[layer].write(0, layerBytes, layers[layer].data());
            if (reportOidnError(job, device) || canceled()) return;
        }
    }

    auto filter = device.newFilter("RT");
    if (reportOidnError(job, device)) return;
    filter.setProgressMonitorFunction([](void *data, double) {
        return !static_cast<PathTraceOidnJob *>(data)->canceled.load(std::memory_order_relaxed);
    }, &job);
    const auto bind = [&](const char *name, size_t layer) {
        const size_t width = size_t(size.width());
        const size_t height = size_t(size.height());
        if (useDeviceBuffers)
            filter.setImage(name, deviceLayers[layer], oidn::Format::Float3, width, height, 0, sizeof(PathTraceHdrPixel));
        else
            filter.setImage(name, layers[layer].data(), oidn::Format::Float3, width, height, 0, sizeof(PathTraceHdrPixel));
    };
    const auto execute = [&] {
        filter.commit();
        if (reportOidnError(job, device)) return false;
        filter.execute();
        return !canceled() && !reportOidnError(job, device);
    };
    // OIDN expects clean guides. Filter both antialiased guides using its auxiliary networks.
    bind("albedo", 1);
    bind("output", 1);
    if (!execute()) return;
    filter.unsetImage("albedo");
    bind("normal", 2);
    bind("output", 2);
    if (!execute()) return;
    bind("color", 0);
    bind("albedo", 1);
    bind("output", 0);
    filter.set("hdr", true);
    filter.set("cleanAux", true);
    if (!execute()) return;
    if (useDeviceBuffers) {
        deviceLayers.front().read(0, layerBytes, layers.front().data());
        if (reportOidnError(job, device) || canceled()) return;
    }

    QImage image(size, QImage::Format_RGBA8888);
    if (image.isNull()) throw std::bad_alloc();
    for (int y = 0; y < size.height(); ++y) {
        if (canceled()) return;
        auto *row = image.scanLine(y);
        for (int x = 0; x < size.width(); ++x) {
            const auto &pixel = layers[0][size_t(y) * size.width() + x];
            for (int channel = 0; channel < 3; ++channel) {
                // Same ACES approximation and gamma as pathDisplayColor in bgfx_path_color.sh.
                const float c = std::isfinite(pixel[channel]) ? std::clamp(pixel[channel], 0.f, 16.f) : 0.f;
                const float mapped = std::clamp(c * (2.51f * c + .03f) / (c * (2.43f * c + .59f) + .14f), 0.f, 1.f);
                row[4 * x + channel] = uchar(std::lround(255.f * std::pow(mapped, 1.f / 2.2f)));
            }
            row[4 * x + 3] = 255;
        }
    }
    job.image = std::move(image);
}
} // namespace
#endif

namespace ForgeCad::Gui {

bool pathTraceOidnAvailable(PathTraceDenoiser denoiser) {
#ifdef FORGECAD_HAS_OIDN
    if (denoiser == PathTraceDenoiser::Oidn) return true;
    const auto type = oidnDeviceType(denoiser);
    if (!type) return false;
    const int count = oidn::getNumPhysicalDevices();
    for (int id = 0; id < count; ++id) {
        if (oidn::PhysicalDeviceRef(id).get<int>("type") == int(*type)) return true;
    }
#else
    Q_UNUSED(denoiser);
#endif
    return false;
}

std::shared_ptr<PathTraceOidnJob> startPathTraceOidn(PathTraceDenoiser denoiser, QSize size, int samples,
                                                       PathTraceHdrLayers layers) {
    auto job = std::make_shared<PathTraceOidnJob>();
#ifdef FORGECAD_HAS_OIDN
    QThreadPool::globalInstance()->start([job, denoiser, size, samples, layers = std::move(layers)]() mutable {
        const auto done = qScopeGuard([&] { job->ready.store(true, std::memory_order_release); });
        try {
            filterOidn(*job, denoiser, size, samples, layers);
        } catch (const std::bad_alloc &) {
            job->error = QStringLiteral("Memoria insufficiente per Open Image Denoise.");
        }
    });
#else
    Q_UNUSED(denoiser);
    Q_UNUSED(size);
    Q_UNUSED(samples);
    Q_UNUSED(layers);
    job->error = QStringLiteral("Open Image Denoise non incluso in questa build.");
    job->ready.store(true, std::memory_order_release);
#endif
    return job;
}

} // namespace ForgeCad::Gui

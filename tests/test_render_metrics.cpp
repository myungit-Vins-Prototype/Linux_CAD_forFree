#include "cad_render_metrics.h"

#include <iostream>
#include <stdexcept>
#include <thread>

using namespace ForgeCad;

static void check(bool passed, const char *description) {
    if (!passed) throw std::runtime_error(description);
}

int main() try {
    RenderMetrics metrics;
    {
        RenderMeasurement off(&metrics);
        check(!off.active() && !RenderMeasurement::counters(), "disabled collection");
        off.complete();
    }
    metrics.submitted();
    check(metrics.snapshot().empty(), "no record while disabled");

    metrics.setEnabled(true);
    metrics.cameraInput(CameraInput::Orbit);
    metrics.cameraInput(CameraInput::Zoom);
    {
        RenderMeasurement frame(&metrics);
        check(frame.active(), "light mode");
        RenderMeasurement::counters()->meshHits = 8;
        {
            RenderMeasurement unrelated(nullptr);
            check(!RenderMeasurement::counters(), "a nested viewport must not pollute frame counters");
        }
        check(RenderMeasurement::counters()->meshHits == 8, "nested scope restored counters");
        frame.sample().gpuCompletedUs = 463;
        frame.complete();
    }
    std::thread worker([] { RenderMetrics::tessellationStarted(); });
    worker.join();
    metrics.submitted();
    metrics.submitted();
    auto samples = metrics.snapshot();
    check(samples.size() == 1, "one submission for one completed frame");
    check(samples[0].input == CameraInput::Orbit && samples[0].inputToSignalUs >= 0, "earliest camera input measured");
    check(samples[0].counters.meshHits == 8 && samples[0].tessellations == 1, "renderer and worker metrics");
    check(samples[0].gpuCompletedUs == 463 && samples[0].intervalUs < 0, "optional timings");

    {
        RenderMeasurement startedBeforeEvent(&metrics);
        metrics.cameraInput(CameraInput::Zoom);
        startedBeforeEvent.complete();
    }
    metrics.submitted();
    check(metrics.snapshot().back().input == CameraInput::None, "input cannot tag an already started frame");
    {
        RenderMeasurement next(&metrics);
        next.complete();
    }
    metrics.submitted();
    check(metrics.snapshot().back().input == CameraInput::Zoom, "next frame inherits input");

    metrics.pause();
    check(!metrics.running() && metrics.snapshot().size() == 3, "pause retains records");
    metrics.setEnabled(true);
    for (int i = 0; i < 4100; ++i) {
        RenderMeasurement frame(&metrics);
        frame.sample().counters.drawCalls = i;
        frame.complete();
        metrics.submitted();
    }
    samples = metrics.snapshot();
    check(metrics.overwrittenSamples() == 4 && samples.size() == 4096, "bounded ring capacity");
    check(samples.front().counters.drawCalls == 4 && samples.back().counters.drawCalls == 4099, "ring export order");
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}

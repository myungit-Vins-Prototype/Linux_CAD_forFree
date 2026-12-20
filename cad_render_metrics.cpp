#include "cad_render_metrics.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace ForgeCad {
namespace {
using Clock = RenderMetrics::Clock;

std::atomic<unsigned> recording{0};
std::atomic<std::uint64_t> tessellations{0};

std::int64_t microseconds(Clock::duration elapsed) {
    return std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
}
}

struct RenderMetrics::Session {
    static constexpr std::size_t capacity = 4096;
    std::array<RenderSample, capacity> samples{};
    std::size_t written = 0;
    const Clock::time_point start = Clock::now();
    Clock::time_point lastSubmission{}, inputTime{}, frameStarted{}, rendered{};
    std::int64_t inputIdle = -1;
    CameraInput input = CameraInput::None;
    RenderSample pending;
    std::uint64_t lastTessellations = tessellations.load(std::memory_order_relaxed);
    bool running = true;
};

thread_local RenderCounters *RenderMeasurement::counters_ = nullptr;

RenderMetrics::RenderMetrics() = default;
RenderMetrics::~RenderMetrics() { pause(); }

void RenderMetrics::setEnabled(bool enable) {
    if (!enable) {
        pause();
        session_.reset();
        return;
    }
    pause();
    session_ = std::make_unique<Session>();
    recording.fetch_add(1, std::memory_order_relaxed);
}

bool RenderMetrics::running() const { return session_ && session_->running; }

void RenderMetrics::pause() {
    if (!running()) return;
    recording.fetch_sub(1, std::memory_order_relaxed);
    session_->running = false;
}

bool RenderMetrics::gpuTimingRequested() {
    static const bool enabled = [] {
        const auto *setting = std::getenv("FORGECAD_PERFORMANCE_GPU");
        return setting && std::strcmp(setting, "1") == 0;
    }();
    return enabled;
}

void RenderMetrics::tessellationStarted() {
    if (recording.load(std::memory_order_relaxed))
        tessellations.fetch_add(1, std::memory_order_relaxed);
}

void RenderMetrics::cameraInput(CameraInput input, Clock::time_point at) {
    if (!running() || session_->input != CameraInput::None) return;
    session_->input = input;
    session_->inputTime = at;
    if (session_->lastSubmission != Clock::time_point{})
        session_->inputIdle = std::max<std::int64_t>(0, microseconds(at - session_->lastSubmission));
}

void RenderMetrics::submitted() {
    if (!running() || session_->rendered == Clock::time_point{}) return;
    auto &session = *session_;
    const auto now = Clock::now();
    auto &sample = session.pending;
    sample.timeUs = microseconds(now - session.start);
    sample.imageToSignalUs = microseconds(now - session.rendered);
    if (session.lastSubmission != Clock::time_point{})
        sample.intervalUs = microseconds(now - session.lastSubmission);
    session.lastSubmission = now;
    // Su alcuni orologi due eventi consecutivi possono avere la stessa
    // lettura. In quel caso conta se l'input era già noto all'inizio del frame.
    const bool ready = session.inputTime < session.frameStarted
        || (session.inputTime == session.frameStarted && sample.input == session.input);
    if (session.input != CameraInput::None && ready) {
        sample.input = session.input;
        sample.inputToSignalUs = microseconds(now - session.inputTime);
        sample.idleBeforeInputUs = session.inputIdle;
        session.input = CameraInput::None;
        session.inputIdle = -1;
    } else sample.input = CameraInput::None;
    const auto total = tessellations.load(std::memory_order_relaxed);
    sample.tessellations = total - session.lastTessellations;
    session.lastTessellations = total;
    session.samples[session.written++ % Session::capacity] = sample;
    session.rendered = {};
}

std::vector<RenderSample> RenderMetrics::snapshot() const {
    if (!session_) return {};
    const auto count = std::min(session_->written, Session::capacity);
    std::vector<RenderSample> samples;
    samples.reserve(count);
    for (auto k = session_->written - count; k < session_->written; ++k)
        samples.push_back(session_->samples[k % Session::capacity]);
    return samples;
}

std::uint64_t RenderMetrics::overwrittenSamples() const {
    return session_ && session_->written > Session::capacity ? session_->written - Session::capacity : 0;
}

RenderMeasurement::RenderMeasurement(RenderMetrics *metrics)
    : metrics_(metrics && metrics->running() ? metrics : nullptr), previous_(counters_) {
    counters_ = metrics_ ? &sample_.counters : nullptr;
    if (metrics_) {
        start_ = RenderMetrics::Clock::now();
        sample_.input = metrics_->session_->input;
    }
}

RenderMeasurement::~RenderMeasurement() { counters_ = previous_; }

void RenderMeasurement::complete() {
    if (!metrics_ || !metrics_->running()) return;
    auto &session = *metrics_->session_;
    if (start_ < session.start) return;
    session.frameStarted = start_;
    session.rendered = RenderMetrics::Clock::now();
    sample_.cpuUs = microseconds(session.rendered - start_);
    session.pending = sample_;
}

}

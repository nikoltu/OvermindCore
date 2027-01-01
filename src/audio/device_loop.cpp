#include "omc/audio/device_loop.hpp"

#include <algorithm>
#include <chrono>

#include "omc/audio/device_retry.hpp"

namespace omc::audio {

DeviceLoop::DeviceLoop(MakeFn make, Options options) : make_(std::move(make)), options_(std::move(options)), gate_(kFallbackRate * options_.edge_ms / 1000) {}

DeviceLoop::~DeviceLoop() { stop(); }

bool DeviceLoop::start(FillFn fill) {
    if (active()) return true;
    stop();
    fill_ = std::move(fill);
    first_open_done_ = false;
    rate_.store(0);
    running_.store(true);
    thread_ = std::thread([this] { run(); });

    bool live = false;
    {
        std::unique_lock<std::mutex> lk(wake_mtx_);
        wake_.wait_for(lk, std::chrono::milliseconds(options_.start_timeout_ms), [&] { return first_open_done_; });
        if (rate_.load() == 0) rate_.store(kFallbackRate);
        live = first_open_done_ && opened_.load();
    }
    if (!live && !options_.wait_for_first_device) stop();
    return live;
}

void DeviceLoop::stop() {
    {
        std::lock_guard<std::mutex> lk(wake_mtx_);
        running_.store(false);
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
    opened_.store(false);
}

void DeviceLoop::pull(std::int16_t* out, std::size_t frames) {
    const bool open = !closing_.load() && !(options_.paused && options_.paused());
    std::lock_guard<std::mutex> lk(pull_mtx_);
    clock_.pulled(frames, gate_.pull(fill_, out, frames, open));
}

void DeviceLoop::reset_gate() {
    std::lock_guard<std::mutex> lk(pull_mtx_);
    gate_.reset();
}

bool DeviceLoop::sleep(std::uint32_t ms) {
    std::unique_lock<std::mutex> lk(wake_mtx_);
    return !wake_.wait_for(lk, std::chrono::milliseconds(ms), [&] { return !running_.load(); });
}

void DeviceLoop::wait_silent(std::uint32_t pause_ms, std::vector<std::int16_t>& scratch) {
    const std::uint32_t slice_ms = 50;
    const std::size_t frames = std::size_t(rate_.load()) * slice_ms / 1000;
    scratch.resize(frames * 2);
    for (std::uint32_t waited = 0; waited < pause_ms; waited += slice_ms) {
        if (!sleep(slice_ms)) return;
        pull(scratch.data(), frames);
        clock_.nothing_waits();
    }
}

void DeviceLoop::play_out(OutputBackend& backend) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(options_.play_out_ms);
    closing_.store(true);
    PumpResult r = PumpResult::Ok;
    std::uint32_t turns = 0;
    while ((r == PumpResult::Ok || r == PumpResult::Played) && std::chrono::steady_clock::now() < end && (turns++ < 2 || !clock_.all_heard())) {
        r = backend.pump();
        clock_.played(backend.played_frames(), backend.rate());
        if (!sleep(std::min<std::uint32_t>(10, backend.pump_interval_ms()))) break;
    }
}

void DeviceLoop::run() {
    const std::unique_ptr<OutputBackend> backend = make_();
    const OutputBackend::PullFn feed = [this](std::int16_t* out, std::size_t frames) { pull(out, frames); };
    std::vector<std::int16_t> scratch;
    DeviceRetry retry;

    reset_gate();
    clock_.opened();
    bool live = backend->open(0, feed);
    std::uint32_t mix_rate = 0;
    {
        std::lock_guard<std::mutex> lk(wake_mtx_);
        if (rate_.load() == 0) rate_.store(live ? backend->rate() : kFallbackRate);
        mix_rate = rate_.load();
        first_open_done_ = true;
        if (live && backend->rate() == mix_rate) opened_.store(true);
    }
    wake_.notify_all();

    while (running_.load()) {
        if (live && backend->rate() != mix_rate) {
            backend->close();
            clock_.closed();
            reset_gate();
            clock_.opened();
            live = backend->open(mix_rate, feed);
        }
        PumpResult r = PumpResult::Lost;
        if (live) {
            opened_.store(true);
            do {
                r = backend->pump();
                if (r == PumpResult::Ok || r == PumpResult::Played) clock_.played(backend->played_frames(), backend->rate());
                if (r == PumpResult::Played) retry.played();
            } while ((r == PumpResult::Ok || r == PumpResult::Played) && sleep(backend->pump_interval_ms()));
        }
        if (!running_.load()) break;
        if (r == PumpResult::Moved && options_.play_out_ms > 0) play_out(*backend);
        backend->close();
        closing_.store(false);
        clock_.closed();
        if (r == PumpResult::Lost) wait_silent(retry.failed(), scratch);
        if (!running_.load()) break;
        reset_gate();
        clock_.opened();
        live = backend->open(mix_rate, feed);
    }
    backend->close();
}

}

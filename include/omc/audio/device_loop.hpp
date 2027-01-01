#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "omc/audio/output_gate.hpp"
#include "omc/audio/speaker_clock.hpp"

namespace omc::audio {

enum class PumpResult { Ok, Played, Lost, Moved };

class OutputBackend {
public:
    using PullFn = std::function<void(std::int16_t* out, std::size_t frames)>;

    virtual ~OutputBackend() = default;
    virtual bool open(std::uint32_t wanted_rate, const PullFn& pull) = 0;
    virtual std::uint32_t rate() const = 0;
    virtual PumpResult pump() = 0;
    virtual void close() = 0;
    virtual std::uint32_t pump_interval_ms() const = 0;
    virtual double played_frames() { return -1.0; }
};

class DeviceLoop {
public:
    using FillFn = OutputGate::FillFn;
    using MakeFn = std::function<std::unique_ptr<OutputBackend>()>;

    static constexpr std::uint32_t kFallbackRate = 44100;

    struct Options {
        bool wait_for_first_device = true;
        std::uint32_t edge_ms = 5;
        std::uint32_t start_timeout_ms = 2000;
        std::uint32_t play_out_ms = 400;
        std::function<bool()> paused;
    };

    DeviceLoop(MakeFn make, Options options);
    ~DeviceLoop();
    DeviceLoop(const DeviceLoop&) = delete;
    DeviceLoop& operator=(const DeviceLoop&) = delete;

    bool start(FillFn fill);
    void stop();
    bool active() const { return running_.load() && opened_.load(); }
    std::uint32_t rate() const { return rate_.load(); }
    std::uint64_t heard_frames() const { return clock_.heard(); }

private:
    void run();
    void pull(std::int16_t* out, std::size_t frames);
    void reset_gate();
    void play_out(OutputBackend& backend);
    bool sleep(std::uint32_t ms);
    void wait_silent(std::uint32_t pause_ms, std::vector<std::int16_t>& scratch);

    MakeFn make_;
    Options options_;
    FillFn fill_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> opened_{false};
    std::atomic<bool> closing_{false};
    std::atomic<std::uint32_t> rate_{0};

    std::mutex pull_mtx_;
    OutputGate gate_;
    SpeakerClock clock_;

    std::mutex wake_mtx_;
    std::condition_variable wake_;
    bool first_open_done_ = false;
};

}

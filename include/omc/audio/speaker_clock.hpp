#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace omc::audio {

class SpeakerClock {
public:
    using Clock = std::chrono::steady_clock;

    void opened();
    void closed();
    void pulled(std::size_t frames, bool filled);
    void nothing_waits();
    void played(double frames, std::uint32_t rate);

    bool all_heard() const { return heard() >= filled(); }
    std::uint64_t filled() const;
    std::uint64_t heard() const { return heard(Clock::now()); }
    std::uint64_t heard(Clock::time_point now) const;

private:
    struct Run {
        std::uint64_t pulled = 0;
        std::uint64_t filled = 0;
        bool sounding = false;
    };
    std::uint64_t filled_at(std::uint64_t pulled) const;

    mutable std::mutex mtx_;
    std::deque<Run> runs_;
    std::uint64_t pulled_ = 0;
    std::uint64_t filled_ = 0;
    std::uint64_t opened_at_ = 0;
    double reached_ = 0.0;
    double rate_ = 0.0;
    Clock::time_point seen_{};
    mutable std::uint64_t heard_ = 0;
};

}

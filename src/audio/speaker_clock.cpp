#include "omc/audio/speaker_clock.hpp"

#include <algorithm>

namespace omc::audio {

void SpeakerClock::opened() {
    std::lock_guard<std::mutex> lk(mtx_);
    opened_at_ = pulled_;
    reached_ = double(pulled_);
    rate_ = 0.0;
}

void SpeakerClock::closed() {
    std::lock_guard<std::mutex> lk(mtx_);
    rate_ = 0.0;
}

void SpeakerClock::pulled(std::size_t frames, bool filled) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (runs_.empty() || runs_.back().sounding != filled) runs_.push_back(Run{pulled_, filled_, filled});
    pulled_ += frames;
    if (filled) filled_ += frames;
    while (runs_.size() > 1 && double(runs_[1].pulled) <= reached_) runs_.pop_front();
}

void SpeakerClock::nothing_waits() {
    std::lock_guard<std::mutex> lk(mtx_);
    opened_at_ = pulled_;
    reached_ = double(pulled_);
    rate_ = 0.0;
}

void SpeakerClock::played(double frames, std::uint32_t rate) {
    std::lock_guard<std::mutex> lk(mtx_);
    reached_ = frames < 0.0 ? double(pulled_) : std::min(double(pulled_), double(opened_at_) + frames);
    rate_ = frames > 0.0 ? double(rate) : 0.0;
    seen_ = Clock::now();
}

std::uint64_t SpeakerClock::filled() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return filled_;
}

std::uint64_t SpeakerClock::filled_at(std::uint64_t pulled) const {
    std::uint64_t out = 0;
    for (const Run& r : runs_) {
        if (r.pulled > pulled) break;
        out = r.filled + (r.sounding ? pulled - r.pulled : 0);
    }
    return std::min(out, filled_);
}

std::uint64_t SpeakerClock::heard(Clock::time_point now) const {
    std::lock_guard<std::mutex> lk(mtx_);
    const double on = rate_ > 0.0 ? std::max(0.0, std::chrono::duration<double>(now - seen_).count()) * rate_ : 0.0;
    heard_ = std::max(heard_, filled_at(std::uint64_t(std::min(double(pulled_), reached_ + on))));
    return heard_;
}

}

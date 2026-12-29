#include "omc/app/replay_states.hpp"

#include <algorithm>
#include <utility>

namespace omc::app {

std::size_t ReplayStates::default_limit() {
#ifdef __ANDROID__
    return std::size_t(64) << 20;
#else
    return std::size_t(256) << 20;
#endif
}

void ReplayStates::configure(int interval_ticks, std::size_t limit_bytes) {
    clear();
    interval_ = std::max(1, interval_ticks);
    limit_ = limit_bytes;
}

const ReplayStates::Entry* ReplayStates::before(int tick) const {
    const auto it = std::upper_bound(entries_.begin(), entries_.end(), tick, [](int t, const Entry& e) { return t < e.tick; });
    return it == entries_.begin() ? nullptr : &*std::prev(it);
}

const ReplayStates::Entry* ReplayStates::at(int tick) const {
    const Entry* e = before(tick);
    return e && e->tick == tick ? e : nullptr;
}

void ReplayStates::add(Entry e) {
    if (!wants(e.tick) || at(e.tick)) return;
    const auto it = std::upper_bound(entries_.begin(), entries_.end(), e.tick, [](int t, const Entry& o) { return t < o.tick; });
    bytes_ += e.bytes;
    entries_.insert(it, std::move(e));
    while (bytes_ > limit_ && entries_.size() > 1) thin();
}

void ReplayStates::thin() {
    const std::size_t was = entries_.size();
    while (entries_.size() == was && entries_.size() > 1 && interval_ < (1 << 29)) {
        interval_ *= 2;
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [this](const Entry& e) { return e.tick % interval_ != 0; }), entries_.end());
    }
    if (entries_.size() == was) entries_.pop_back();
    bytes_ = 0;
    for (const Entry& e : entries_) bytes_ += e.bytes;
}

void ReplayStates::clear() {
    entries_.clear();
    bytes_ = 0;
}

}

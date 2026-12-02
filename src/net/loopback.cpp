#include "omc/net/loopback.hpp"

#include <algorithm>

namespace omc::net {

uint64_t FaultInjector::next() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 7;
    rng_ ^= rng_ << 17;
    return rng_;
}

double FaultInjector::release_time(double now_ms, double previous) {
    double jitter = 0.0;
    if (jitter_ms_ > 0) jitter = double(next() % uint64_t(jitter_ms_ + 1));
    return std::max(std::max(now_ms + double(delay_ms_) + jitter, frozen_until_), previous);
}

void LoopbackLink::send(double now_ms, std::vector<uint8_t> bytes) {
    const double at = fault_.release_time(now_ms, last_release_);
    last_release_ = at;
    bytes_sent_ += bytes.size();
    queue_.emplace_back(at, std::move(bytes));
}

bool LoopbackLink::receive(double now_ms, std::vector<uint8_t>& out) {
    if (queue_.empty() || fault_.frozen(now_ms) || queue_.front().first > now_ms) return false;
    out = std::move(queue_.front().second);
    queue_.pop_front();
    return true;
}

}

#pragma once

#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace omc::net {

class FaultInjector {
public:
    explicit FaultInjector(uint64_t seed = 1) : rng_(seed ? seed : 1) {}

    void delay(int32_t delay_ms, int32_t jitter_ms) {
        delay_ms_ = delay_ms;
        jitter_ms_ = jitter_ms;
    }
    void freeze(double now_ms, double ms) { frozen_until_ = now_ms + ms; }
    void thaw() { frozen_until_ = 0.0; }
    bool frozen(double now_ms) const { return now_ms < frozen_until_; }
    double release_time(double now_ms, double previous);

private:
    uint64_t next();
    uint64_t rng_;
    int32_t delay_ms_ = 0;
    int32_t jitter_ms_ = 0;
    double frozen_until_ = 0.0;
};

class LoopbackLink {
public:
    explicit LoopbackLink(uint64_t seed = 1) : fault_(seed) {}

    void send(double now_ms, std::vector<uint8_t> bytes);
    bool receive(double now_ms, std::vector<uint8_t>& out);
    FaultInjector& fault() { return fault_; }
    std::size_t in_flight() const { return queue_.size(); }
    uint64_t bytes_sent() const { return bytes_sent_; }

private:
    FaultInjector fault_;
    std::deque<std::pair<double, std::vector<uint8_t>>> queue_;
    double last_release_ = 0.0;
    uint64_t bytes_sent_ = 0;
};

}

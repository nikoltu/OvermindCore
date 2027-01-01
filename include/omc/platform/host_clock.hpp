#pragma once

#include <cstdint>

namespace omc::platform {

std::int64_t host_ticks();
std::int64_t host_tick_rate();
void host_sleep_ms(int ms);
void host_sleep_precise(double ms);

class FrameClock {
public:
    void reset() { prev_ = host_ticks(); }
    float tick() {
        const std::int64_t now = host_ticks();
        const float dt = float(double(now - prev_) * 1000.0 / double(rate_));
        prev_ = now;
        return dt;
    }

private:
    std::int64_t rate_ = host_tick_rate();
    std::int64_t prev_ = host_ticks();
};

}

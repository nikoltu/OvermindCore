#include "omc/net/hold_up.hpp"

#include <algorithm>

namespace omc::net {

namespace {

constexpr double kLongestStepMs = 1000.0;

}

void HoldUp::note(double now_ms, bool holding, double keep_ms) {
    if (holding && last_ >= 0.0 && now_ms > last_) {
        const double from = std::max(last_, now_ms - kLongestStepMs);
        if (open_ && !spans_.empty() && spans_.back().second == from) spans_.back().second = now_ms;
        else spans_.emplace_back(from, now_ms);
    }
    open_ = holding;
    last_ = now_ms;
    while (!spans_.empty() && spans_.front().second <= now_ms - keep_ms) spans_.pop_front();
}

double HoldUp::within(double now_ms, double window_ms) const {
    double sum = 0.0;
    for (const auto& [from, to] : spans_) sum += std::max(0.0, to - std::max(from, now_ms - window_ms));
    return sum;
}

}

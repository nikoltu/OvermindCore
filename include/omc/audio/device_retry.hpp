#pragma once

#include <algorithm>
#include <cstdint>

namespace omc::audio {

struct DeviceRetry {
    static constexpr std::uint32_t kFirstPauseMs = 250;
    static constexpr std::uint32_t kLongestPauseMs = 2000;

    std::uint32_t failures = 0;

    std::uint32_t failed() {
        const std::uint32_t pause = std::min(kLongestPauseMs, kFirstPauseMs << std::min<std::uint32_t>(failures, 8));
        if (failures < 8) ++failures;
        return pause;
    }
    void played() { failures = 0; }
};

}

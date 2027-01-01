#pragma once

#include <atomic>
#include <cstdint>

namespace omc::render {

enum class DeviceKind : int { Unknown = 0, Integrated = 1, Discrete = 2, Virtual = 3, Cpu = 4 };

struct FirstLevel {
    int preset = 1;
    int scale_pct = 100;
    bool full_textures = false;
};

inline FirstLevel first_level(DeviceKind kind, std::uint64_t heap_mb, bool mobile) {
    if (kind == DeviceKind::Cpu) return {0, 75};
    if (mobile) return heap_mb < 3072 ? FirstLevel{0, 75} : heap_mb < 8192 ? FirstLevel{0, 100} : FirstLevel{1, 100, true};
    if (kind != DeviceKind::Discrete) return {1, 100};
    return heap_mb < 3072 ? FirstLevel{1, 100} : heap_mb < 6144 ? FirstLevel{2, 100} : FirstLevel{3, 100};
}

struct DeviceFacts {
    std::atomic<int> kind{int(DeviceKind::Unknown)};
    std::atomic<std::uint64_t> heap_mb{0};
    std::atomic<bool> fresh{false};
};

inline DeviceFacts& device_facts() {
    static DeviceFacts f;
    return f;
}

}

#include "omc/platform/file.hpp"
#include "omc/platform/host_clock.hpp"

#include <time.h>

#include <chrono>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace omc::platform {

fs::path u8path(const std::string& utf8) {
    return fs::path(utf8);
}

std::string u8string(const fs::path& p) {
    return p.string();
}

bool utf8_command_line(std::vector<std::string>& out) {
    (void)out;
    return false;
}

std::int64_t host_ticks() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return std::int64_t(ts.tv_sec) * host_tick_rate() + ts.tv_nsec;
}

std::int64_t host_tick_rate() { return 1000000000; }

void host_sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

}

#include "omc/app/setting_trouble.hpp"

#include <mutex>

#include "omc/platform/disk_room.hpp"

namespace omc::app {

namespace {

struct Unwritten {
    std::mutex mutex;
    bool noted = false;
    std::string folder;
    std::uintmax_t bytes = 0;
};

Unwritten& unwritten() {
    static Unwritten u;
    return u;
}

}

void note_setting_unwritten(const std::string& folder, std::uintmax_t bytes) {
    Unwritten& u = unwritten();
    const std::lock_guard<std::mutex> lock(u.mutex);
    u.noted = true;
    u.folder = folder;
    u.bytes = bytes;
}

std::string setting_trouble(const std::string& words) {
    Unwritten& u = unwritten();
    const std::lock_guard<std::mutex> lock(u.mutex);
    const std::string why = u.noted ? omc::platform::why_not_written(u.folder, u.bytes, {}) : std::string();
    return why.empty() ? words : words + (words.back() == '.' ? " " : ". ") + why;
}

}

#pragma once

#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "omc/app/platform.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

struct StartProgress {
    std::atomic<int> done{0};
    std::atomic<int> total{0};
    std::atomic<bool> cancel{false};
    std::atomic<int> unread{0};

    float fraction() const;
};

enum class MapRead { No, Yes, Unread };

using MapNamer = std::function<MapRead(const casc::Storage& store, const std::string& path, std::string& name)>;

std::string name_map_bytes(const std::string& path, std::vector<std::uint8_t> bytes);

MapRead name_store_map(const casc::Storage& store, const std::string& path, std::string& name);

std::vector<platform::MapEntry> scan_store_maps(const casc::Storage& store, int threads, StartProgress& progress, const MapNamer& namer = name_store_map);

std::vector<platform::MapEntry> cached_store_maps(const casc::Storage& store, int threads, StartProgress& progress, const MapNamer& namer = name_store_map);

int start_scan_threads();

class StartJob {
public:
    explicit StartJob(std::function<void(StartProgress&)> work, int steps = 0);
    ~StartJob();
    StartJob(const StartJob&) = delete;
    StartJob& operator=(const StartJob&) = delete;

    bool ready() const { return ready_.load(); }
    float fraction() const { return progress_.fraction(); }
    const StartProgress& progress() const { return progress_; }
    void finish();

private:
    StartProgress progress_;
    std::atomic<bool> ready_{false};
    std::exception_ptr error_;
    std::thread thread_;
};

inline constexpr int kStartMenuSteps = 200;
inline constexpr int kStartFrameSteps = 10;
float start_fraction(const StartProgress& maps, const StartProgress* menu);

void paint_start_progress(std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, float fraction);

}

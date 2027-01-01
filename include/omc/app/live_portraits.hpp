#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/app/mission_text.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

struct LivePortrait {
    std::string key;
    std::uint32_t w = 0, h = 0;
    double start_ms = 0.0;
    double drawn_ms = -1.0;
    double asked_ms = 0.0;
    std::vector<std::uint8_t> picture;
};

class LivePortraits {
public:
    static constexpr double kKeptMs = 1000.0;
    static constexpr std::size_t kBytes = 48u << 20, kSmallBytes = 12u << 20;

    LivePortrait& at(const std::string& key, std::uint32_t w, std::uint32_t h, double now_ms, bool& fresh);
    std::size_t bytes() const;
    std::size_t count() const { return all_.size(); }

private:
    std::vector<LivePortrait> all_;
};

bool face_comes(const MissionPortraitImage& image);

class KeptFaces {
public:
    ui::PaintImage take(std::int32_t place, const std::string& who, MissionPortraitImage image);

private:
    struct Face {
        std::string who;
        MissionPortraitImage image;
    };
    std::map<std::int32_t, Face> faces_;
};

}

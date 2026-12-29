#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/screen_state.hpp"
#include "omc/campaign/text_tags.hpp"
#include "omc/script/state.hpp"

namespace omc::campaign {

struct FogLook {
    DialogColor color;
    double density = 0.0, falloff = 0.0, start_height = 0.0;
    bool has_color = false, has_density = false, has_falloff = false, has_start_height = false;
};

struct DayClock {
    std::string time;
    bool paused = false;
    double length_seconds = 0.0;
};

struct CameraShake {
    int position = 0, direction = 0;
    double amplitude = 0.0, frequency = 0.0, random_percent = 0.0, duration = 0.0;
    std::int64_t start_tick = 0;
};

struct CameraLook {
    double x = 0.0, y = 0.0, duration = 0.0, velocity = 0.0, decelerate = 0.0;
    std::int64_t start_tick = 0;
    bool set = false;
};

struct TextureVideo {
    int component = 0, fps = 0, flags = 0, sound = 0;
    std::string attach;
    bool playing = false;
    std::int64_t start_tick = 0;
};

struct CustomDialog {
    std::int32_t dialog = 0, yes = 0, no = 0;
    bool paused = false;
};

struct TextCrawl {
    std::int32_t dialog = 0;
    std::int64_t end_tick = 0;
};

struct TriggerWait {
    std::uint32_t thread = 0;
    std::int64_t trigger = 0, count = 0;
    bool until_done = false;
};

struct HubViewState {
    std::map<std::int32_t, TextTagLook> tag_looks;
    FogLook fog;
    DayClock day;
    std::map<int, CameraShake> shakes;
    std::map<int, CameraLook> looks;
    std::map<std::string, TextureVideo> videos;
    std::vector<std::string> texture_groups;
    CustomDialog custom_dialog;
    TextCrawl crawl;
    std::vector<TriggerWait> trigger_waits;
    std::int64_t save_requests = 0, save_tick = 0;
    ScreenState screens;

    bool empty() const;
    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
};

}

#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/dialog_system.hpp"
#include "omc/campaign/per_player.hpp"
#include "omc/core/fixed.hpp"

namespace omc::campaign {

struct TagPoint {
    sim::Fixed x, y, z;
};

struct TagScreen {
    std::int32_t x = 0, y = 0;
};

struct TextTagLook {
    TagScreen background_offset;
    TagScreen max_size;
    std::int32_t align_h = -1, align_v = -1;
    std::int32_t text_h = -1, text_v = -1;
    std::int32_t shadow = -1;
    std::string edge_image;
    std::int32_t edge = 0;
    TagScreen edge_offset;
};

struct TextTag {
    std::int32_t id = 0;
    std::string text, style;
    std::int32_t size = 24;
    DialogColor color;
    std::int32_t transparency = 0;
    bool on_unit = false;
    std::uint32_t unit = 0;
    std::string attach;
    TagPoint point;
    sim::Fixed height;
    TagScreen offset;
    TagPoint velocity;
    TagScreen screen_velocity;
    std::int64_t moving_since = 0;
    TagPoint moved;
    TagScreen screen_moved;
    DialogImage background;
    DialogColor background_color;
    bool background_shown = false;
    PlayerMask visible = kAllPlayers;
    std::int64_t created = 0;
    std::int64_t end_tick = 0;
    std::int64_t fade_ticks = 0;
    bool paused = false;
    std::int64_t paused_at = 0;
    bool border_set = false;
    TagScreen border;

    std::int64_t clock(std::int64_t tick) const { return paused ? std::min(tick, paused_at) : tick; }
    double clock(double tick) const { return paused ? std::min(tick, double(paused_at)) : tick; }
    void drift(double tick, double& x, double& y, double& z) const;
    void screen_drift(double tick, double& x, double& y) const;
    float alpha(double tick) const;
};

class TextTags {
public:
    std::int32_t create_at(const std::string& text, std::int32_t size, const TagPoint& point, PlayerMask players, std::int64_t tick);
    std::int32_t create_on(const std::string& text, std::int32_t size, std::uint32_t unit, sim::Fixed height, PlayerMask players, std::int64_t tick);
    bool destroy(std::int32_t tag);
    void destroy_all();
    std::int32_t last() const { return last_; }
    const TextTag* tag(std::int32_t id) const;
    const std::map<std::int32_t, TextTag>& tags() const { return tags_; }

    bool set_text(std::int32_t tag, const std::string& text);
    bool set_style(std::int32_t tag, const std::string& style);
    bool set_size(std::int32_t tag, std::int32_t size);
    bool set_color(std::int32_t tag, const DialogColor& color);
    bool set_transparency(std::int32_t tag, std::int32_t percent);
    bool attach_point(std::int32_t tag, const TagPoint& point);
    bool attach_unit(std::int32_t tag, std::uint32_t unit, const std::string& attach = {});
    bool set_height(std::int32_t tag, sim::Fixed height);
    bool set_offset(std::int32_t tag, std::int32_t x, std::int32_t y);
    bool set_velocity(std::int32_t tag, const TagPoint& per_second, std::int64_t tick);
    bool set_screen_velocity(std::int32_t tag, std::int32_t x, std::int32_t y, std::int64_t tick);
    bool set_background(std::int32_t tag, const DialogImage& image, const DialogColor& color);
    bool set_border(std::int32_t tag, std::int32_t width, std::int32_t height);
    bool set_background_shown(std::int32_t tag, bool on);
    bool set_visible(std::int32_t tag, PlayerMask players, bool on);
    bool set_life(std::int32_t tag, std::int64_t ticks, std::int64_t tick);
    bool set_fade(std::int32_t tag, std::int64_t ticks);
    bool pause(std::int32_t tag, bool on, std::int64_t tick);
    bool fade_out(std::int32_t tag, std::int64_t ticks, std::int64_t tick);
    void unit_gone(std::uint32_t unit, bool keep, const TagPoint& where);

    void advance(std::int64_t tick);

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

private:
    TextTag* find(std::int32_t id);
    std::int32_t add(TextTag tag, PlayerMask players, std::int64_t tick);
    std::map<std::int32_t, TextTag> tags_;
    std::int32_t next_id_ = 1, last_ = 0;
};

}

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "omc/campaign/dialog_system.hpp"
#include "omc/campaign/per_player.hpp"

namespace omc::campaign {

class ConversationPlayer;
class MissionScript;

enum class PortraitSource : std::uint8_t { Model, Film };
enum class PortraitLoad : std::uint8_t { Waiting, Ready, Failed };
enum class PortraitEventType : std::uint8_t { Loaded, LoadFailed, AnimationFinished, FilmFinished };

struct PortraitTalk {
    std::string speaker, model, animation;
    std::int64_t start_tick = 0;
    std::string sound;
    std::int64_t unit = -1;
};

std::optional<PortraitTalk> talk_of(const ConversationPlayer& talk);
std::vector<PortraitTalk> talks_of(const MissionScript& script);

struct PortraitFollow {
    std::string speaker;
    std::string talk_animation;
    bool any_speaker = false;
    bool take_model = false;
    bool hide_when_silent = false;
};

struct PortraitClip {
    std::string name, animation;
    bool holds = false;
    std::int64_t start = 0;
};

struct Portrait {
    std::int32_t id = 0;
    PortraitSource source = PortraitSource::Model;
    std::string model, camera, light;
    DialogFilm film;
    DialogSize size;
    DialogPlace place;
    bool full_screen = false;
    std::string animation, idle;
    bool animation_loops = true;
    std::int64_t animation_start = 0, animation_end = 0, paused_at = -1;
    bool turns = false;
    std::int64_t turned_at = -1;
    DialogImage border, background, waiting;
    DialogColor background_color, tint;
    bool border_shown = true, background_shown = true;
    std::int32_t transparency = 0;
    std::int32_t channel = 0, order = 0;
    bool muted = false;
    bool offscreen = false;
    PlayerMask visible = 0;
    PortraitLoad load = PortraitLoad::Waiting;
    std::int32_t load_serial = 0;
    bool following = false, talking = false;
    PortraitFollow follow;
    std::int64_t talk_start = 0;
    std::int64_t film_length = 0;
    bool film_reported = false;
    bool holds = false;
    std::string clip, closing;
    PortraitClip base;

    bool shown(int player) const { return (visible & player_bit(player)) && !(following && follow.hide_when_silent && !talking); }
};

struct PortraitEvent {
    PortraitEventType type = PortraitEventType::Loaded;
    std::int32_t portrait = 0;
    std::string animation;
};

struct PortraitReport {
    std::int32_t portrait = 0;
    std::int32_t serial = 0;
    bool failed = false;
};

std::string encode_portrait_report(const PortraitReport& in);
bool decode_portrait_report(std::int32_t portrait, std::int32_t value, const std::string& text, PortraitReport& out);

struct PortraitLengths {
    virtual ~PortraitLengths() = default;
    virtual std::int64_t animation_ticks(const std::string&, const std::string&) { return 0; }
    virtual std::int64_t film_ticks(const std::string&) { return 0; }
};

class Portraits {
public:
    explicit Portraits(PortraitLengths& lengths) : lengths_(lengths) {}

    std::int32_t create_model(const std::string& model, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h, std::int64_t tick);
    std::int32_t create_film(const std::string& path, bool loop, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                             std::int64_t tick);
    bool destroy(std::int32_t id);
    void destroy_all();
    std::int32_t last() const { return last_; }
    const Portrait* portrait(std::int32_t id) const;
    const std::map<std::int32_t, Portrait>& portraits() const { return portraits_; }
    std::vector<const Portrait*> draw_order() const;

    bool set_model(std::int32_t id, const std::string& model, std::int64_t tick);
    bool set_film(std::int32_t id, const std::string& path, bool loop, std::int64_t tick);
    bool play_film(std::int32_t id, bool on, std::int64_t tick);
    bool rewind_film(std::int32_t id, std::int64_t tick);
    bool set_camera(std::int32_t id, const std::string& camera);
    bool set_place(std::int32_t id, DialogAnchor anchor, std::int32_t x, std::int32_t y);
    bool set_size(std::int32_t id, std::int32_t w, std::int32_t h);
    bool set_full_screen(std::int32_t id, bool on);
    bool set_visible(std::int32_t id, PlayerMask players, bool on);
    bool set_turns(std::int32_t id, bool on);
    bool turn(std::int32_t id, std::int64_t tick);
    bool appear(std::int32_t id, PlayerMask players, bool on, std::int64_t tick);
    bool set_border(std::int32_t id, const DialogImage& image);
    bool set_border_shown(std::int32_t id, bool on);
    bool set_background(std::int32_t id, const DialogImage& image, const DialogColor& color);
    bool set_background_shown(std::int32_t id, bool on);
    bool set_waiting(std::int32_t id, const DialogImage& image);
    bool set_tint(std::int32_t id, const DialogColor& color);
    bool set_transparency(std::int32_t id, std::int32_t percent);
    bool set_channel(std::int32_t id, std::int32_t channel);
    bool set_order(std::int32_t id, std::int32_t order);
    bool set_muted(std::int32_t id, bool on);
    bool set_offscreen(std::int32_t id, bool on);
    bool set_paused(std::int32_t id, bool on, std::int64_t tick);
    bool set_light(std::int32_t id, const std::string& light);

    bool play(std::int32_t id, const std::string& animation, bool loop, std::int64_t tick);
    bool clip_message(std::int32_t id, const std::string& message, std::int64_t tick);
    bool set_idle(std::int32_t id, const std::string& animation, std::int64_t tick);
    bool follow(std::int32_t id, const PortraitFollow& how);
    bool unfollow(std::int32_t id, std::int64_t tick);

    void set_instant_load(bool on) { instant_load_ = on; }
    void submit(const PortraitReport& in) { reports_.push_back(in); }
    void advance(std::int64_t tick, const std::vector<PortraitTalk>& talks = {});
    bool next_event(PortraitEvent& out);

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

private:
    Portrait* find(std::int32_t id);
    std::int32_t add(Portrait p, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h);
    void start(Portrait& p, const std::string& animation, bool loop, std::int64_t tick);
    void start_base(Portrait& p, std::int64_t tick);
    void resume_base(Portrait& p, std::int64_t tick);
    void reload(Portrait& p);
    void hear(Portrait& p, const std::vector<PortraitTalk>& talks, std::int64_t tick);

    PortraitLengths& lengths_;
    std::map<std::int32_t, Portrait> portraits_;
    std::deque<PortraitReport> reports_;
    std::deque<PortraitEvent> events_;
    std::int32_t next_id_ = 1, last_ = 0, next_serial_ = 1;
    bool instant_load_ = false;
};

}

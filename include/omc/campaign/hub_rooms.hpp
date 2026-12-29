#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace omc::script {
class StateReader;
class StateWriter;
}

namespace omc::campaign {

inline constexpr int kHubPlayers = 32;
inline constexpr std::int32_t kHubSpan = 10000;

using HubPolygon = std::vector<std::pair<std::int32_t, std::int32_t>>;

enum class HubPhase : std::uint8_t { Still, FadeOut, Loading, FadeIn, Count };
enum class HubLayerKind : std::uint8_t { Panel, Dialog, Film, Conversation, Count };
enum class HubMenu : std::uint8_t { Resume, Load, Save, Options, Quit, Count };
enum class HubAction : std::uint8_t { Enter, Click, Back, Menu, Loaded, Count };
enum class HubEventKind : std::uint8_t { Left, Entered, Clicked, Back, Menu, Count };

struct HubRoom {
    std::int32_t id = 0;
    std::string name;
    std::string image;
    std::string tip;
    std::int32_t order = 0;
    bool shown = true;
    bool enabled = true;
    bool fresh = false;
};

struct HubObject {
    std::int32_t id = 0;
    std::int32_t room = 0;
    std::string label;
    std::string tip;
    std::int32_t order = 0;
    std::uint32_t unit = 0;
    bool shown = true;
    bool enabled = true;
    bool fresh = false;
    std::vector<HubPolygon> polygons;
};

struct HubLayer {
    HubLayerKind kind = HubLayerKind::Panel;
    std::int32_t id = 0;
    bool back = true;
};

struct HubInput {
    std::int32_t tick = 0;
    std::int32_t player = 0;
    HubAction action = HubAction::Enter;
    std::int32_t target = 0;
};

struct HubEvent {
    std::uint32_t serial = 0;
    std::int32_t tick = 0;
    std::int32_t player = 0;
    HubEventKind kind = HubEventKind::Left;
    std::int32_t target = 0;
    std::int32_t detail = 0;
};

class HubRooms {
  public:
    using Loader = std::function<void(std::int32_t room)>;

    std::int32_t create_room(const std::string& name);
    std::int32_t create_object(std::int32_t room, const std::string& label);
    bool destroy_room(std::int32_t id);
    bool destroy_object(std::int32_t id);
    std::int32_t last_room() const { return last_room_; }
    std::int32_t last_object() const { return last_object_; }

    const HubRoom* room(std::int32_t id) const;
    const HubObject* object(std::int32_t id) const;
    std::vector<std::int32_t> rooms() const;
    std::vector<std::int32_t> objects(std::int32_t room) const;

    bool set_room_name(std::int32_t id, const std::string& name);
    bool set_room_image(std::int32_t id, const std::string& image);
    bool set_room_tip(std::int32_t id, const std::string& tip);
    bool set_room_order(std::int32_t id, std::int32_t order);
    bool set_room_enabled(std::int32_t id, bool on);
    bool set_room_fresh(std::int32_t id, bool on);

    bool set_label(std::int32_t id, const std::string& label);
    bool set_tip(std::int32_t id, const std::string& tip);
    bool set_order(std::int32_t id, std::int32_t order);
    bool set_unit(std::int32_t id, std::uint32_t unit);
    bool set_shown(std::int32_t id, bool on);
    bool set_enabled(std::int32_t id, bool on);
    bool set_fresh(std::int32_t id, bool on);
    bool add_polygon(std::int32_t id, HubPolygon points);
    bool clear_polygons(std::int32_t id);

    void set_menu_enabled(HubMenu entry, bool on);
    bool menu_enabled(HubMenu entry) const;

    void set_fade(std::int32_t out_ticks, std::int32_t in_ticks);
    std::int32_t fade_out() const { return out_ticks_; }
    std::int32_t fade_in() const { return in_ticks_; }
    void set_loader(Loader loader) { loader_ = std::move(loader); }

    bool change_room(std::int32_t id, int player = 0);
    std::int32_t current() const { return current_; }
    std::int32_t target() const { return target_; }
    HubPhase phase() const { return phase_; }
    std::int32_t phase_left() const { return left_; }
    float darkness(float tick_part) const;

    std::int32_t open_layer(HubLayerKind kind, bool back);
    bool close_layer(std::int32_t id);
    const std::vector<HubLayer>& layers() const { return layers_; }

    bool room_open(std::int32_t id) const;
    bool object_open(std::int32_t id) const;
    bool back_open() const;
    bool menu_open() const;

    bool submit(const HubInput& input);
    void step(std::int32_t tick);
    bool next_event(HubEvent& out);
    std::size_t waiting() const { return queue_.size(); }
    const std::vector<HubInput>& log() const { return log_; }
    std::uint32_t revision() const { return revision_; }

    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);

  private:
    HubRoom* edit_room(std::int32_t id);
    HubObject* edit(std::int32_t id);
    void apply(const HubInput& in);
    void advance(std::int32_t tick);
    void black(std::int32_t tick);
    void arrive(std::int32_t tick);
    void emit(std::int32_t tick, std::int32_t player, HubEventKind kind, std::int32_t target, std::int32_t detail);
    bool sound() const;

    std::map<std::int32_t, HubRoom> rooms_;
    std::map<std::int32_t, HubObject> objects_;
    std::int32_t next_id_ = 1;
    std::int32_t last_room_ = 0, last_object_ = 0;
    std::uint32_t menu_ = 0xffffffffu;
    std::int32_t out_ticks_ = 6, in_ticks_ = 6;
    std::int32_t current_ = 0, target_ = 0, mover_ = 0, left_ = 0;
    HubPhase phase_ = HubPhase::Still;
    bool ask_ = false;
    Loader loader_;
    std::vector<HubLayer> layers_;
    std::vector<HubInput> queue_, log_;
    std::deque<HubEvent> events_;
    std::uint32_t serial_ = 0, revision_ = 1;
};

}

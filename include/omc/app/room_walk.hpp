#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace omc::campaign {
class MissionScript;
}

namespace omc::sim {
class World;
}

namespace omc::app {

struct RoomWalkRow {
    std::string room;
    int missions = 0;
    bool button = false;
    std::string what;
    std::string handler;
    std::string followed;
    std::string missing;
    std::string back;
    std::size_t errors = 0;
};

struct RoomWalkHand {
    std::function<bool(std::uint32_t unit, float& x, float& y, std::string& over)> thing;
    std::function<bool(std::int32_t item, float& x, float& y)> button;
    int missions = 0;
    int player = 1;
};

struct RoomWalkMove {
    bool active = false;
    float x = 0.0f, y = 0.0f;
    std::uint32_t unit = ~std::uint32_t(0);
    std::int32_t item = 0;
    bool down = false, pressed = false, released = false, escape = false;
};

class RoomWalk {
  public:
    explicit RoomWalk(std::string file);

    RoomWalkMove step(const campaign::MissionScript& script, const sim::World& world, const RoomWalkHand& hand);
    void outside(const std::string& map);

    bool done() const { return stage_ == Stage::Done; }
    const std::vector<RoomWalkRow>& rows() const { return rows_; }

    static std::vector<std::uint32_t> things(const campaign::MissionScript& script, const sim::World& world, int player);
    static std::vector<std::int32_t> buttons(const campaign::MissionScript& script, int player);
    static std::string room_name(const campaign::MissionScript& script, int player);

  private:
    enum class Stage { Settle, Hover, Press, Hold, Watch, Done };
    struct Runs {
        std::int64_t tried = 0, ran = 0;
        bool heard = false, going = false;
    };
    struct Target {
        bool button = false;
        std::uint32_t unit = ~std::uint32_t(0);
        std::int32_t item = 0;
        std::string name;
    };

    unsigned signals(const campaign::MissionScript& script, const sim::World& world) const;
    const Target* way_back(const campaign::MissionScript& script);
    std::vector<std::int64_t> listeners(const campaign::MissionScript& script, const Target& target) const;
    Runs runs(const campaign::MissionScript& script) const;
    void begin_room(const campaign::MissionScript& script, const sim::World& world, unsigned kept);
    void choose(const campaign::MissionScript& script, const sim::World& world);
    bool aim(const RoomWalkHand& hand, std::string& over);
    void turn(Stage stage, std::int64_t tick);
    void press_aside(Target target, std::int64_t tick);
    std::string key_of(const std::string& name) const { return room_ + "|" + name; }
    void note_start(const campaign::MissionScript& script);
    void note_seen(const campaign::MissionScript& script, unsigned now_on);
    void watch(const campaign::MissionScript& script, const sim::World& world, RoomWalkMove& move);
    void finish(const campaign::MissionScript& script, bool back);
    void write(const RoomWalkRow& row);
    void say(const std::string& line);
    static std::string label(const campaign::MissionScript& script, std::int32_t item, int player);

    std::string file_;
    Stage stage_ = Stage::Settle;
    int player_ = 1;
    int missions_ = 0;
    std::int64_t last_tick_ = -1;
    const void* script_seen_ = nullptr;
    std::int64_t stage_tick_ = 0;
    std::int64_t quiet_tick_ = -1;
    std::int64_t escape_tick_ = 0;
    int stage_frames_ = 0;
    int escapes_ = 0;
    int asides_ = 0;

    bool room_known_ = false;
    std::string room_;
    std::int64_t camera_unit_ = 0;
    std::string camera_;
    unsigned ignored_ = 0;
    bool had_things_ = false;
    std::set<std::string> closed_;
    std::map<std::string, int> tried_;
    std::set<std::string> walked_;
    std::map<std::string, std::string> leads_to_;

    Target target_, back_;
    RoomWalkRow row_;
    bool pending_ = false;
    bool moving_on_ = false;
    bool aside_ = false;
    bool away_ = false;
    std::vector<std::int64_t> heard_by_;
    Runs before_;
    std::map<std::string, std::uint64_t> missing_before_;
    std::size_t errors_before_ = 0;
    std::uint64_t scene_before_ = 0, music_before_ = 0;
    std::size_t sounds_before_ = 0;
    std::int64_t click_tick_ = 0;
    std::vector<std::string> followed_;
    std::string new_room_;
    float x_ = 0.0f, y_ = 0.0f;
    std::vector<RoomWalkRow> rows_;
};

}

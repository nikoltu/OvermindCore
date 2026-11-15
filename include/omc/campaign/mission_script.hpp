#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/formats/placed_objects.hpp"
#include "omc/formats/regions.hpp"
#include "omc/script/program.hpp"
#include "omc/script/runtime.hpp"
#include "omc/sim/world.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::campaign {

std::vector<std::string> mission_script_roots(const casc::Storage& store, const std::string& map_prefix);

struct MissionScriptLoad {
    std::vector<std::string> roots;
    script::ScriptBundle bundle;
    script::CompileResult compiled;
    std::unordered_map<std::string, std::string> trigger_strings;
    std::vector<formats::MapRegion> regions;
    std::size_t game_strings = 0;
    bool ok() const { return bundle.errors.empty() && compiled.ok(); }
};

MissionScriptLoad load_mission_script(const casc::Storage& store, const std::string& map_prefix);

std::unordered_map<std::string, std::string> parse_trigger_strings(const std::vector<std::uint8_t>& txt);

struct RegionObj : script::Object {
    formats::MapRegion region;
    bool entire_map = false;
};

struct CameraInfoObj : script::Object {
    formats::PlacedCamera camera;
};

struct DoodadObj : script::Object {
    int placed_id = 0;
    std::string type;
};

struct SoundLinkObj : script::Object {
    std::string sound;
    int index = 0;
};

struct BankStoreValue {
    enum class Type : std::uint8_t { Int, Fixed, Flag, String, Text, Point } type = Type::Int;
    std::int64_t i = 0;
    std::string s;
    double x = 0, y = 0;
};

struct BankStore {
    std::string name;
    int player = 0;
    bool exists = false;
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, BankStoreValue>>>> sections;
    std::vector<std::pair<std::string, BankStoreValue>>* section(const std::string& n, bool create);
    BankStoreValue* value(const std::string& sec, const std::string& key, bool create);
    std::string to_xml() const;
    bool from_xml(const std::string& xml);
};

struct BankObj : script::Object {
    std::string key;
};

struct UnitFilterObj : script::Object {
    std::uint32_t req[2] = {0, 0};
    std::uint32_t exc[2] = {0, 0};
};

class MissionScript {
  public:
    MissionScript(std::shared_ptr<const script::Program> program, sim::World& world,
                  const formats::PlacedObjects& objects, std::vector<formats::MapRegion> regions,
                  std::unordered_map<std::string, std::string> strings, std::uint64_t seed = 1);

    script::ScriptRuntime& runtime() { return rt_; }
    const script::ScriptRuntime& runtime() const { return rt_; }

    bool start();
    void step_to(std::int64_t tick);

    std::int64_t unit_handle(std::uint32_t world_id) const { return std::int64_t(world_id) + 1; }
    std::int64_t handle_for_placed(int placed_id) const;
    const std::string& unit_type(std::int64_t handle) const;

    std::size_t deaths_seen() const { return deaths_seen_; }
    std::size_t units_created() const { return created_; }
    int game_over_player() const { return game_over_player_; }
    int game_over_type() const { return game_over_type_; }

    void set_difficulty(int d) { difficulty_ = d; }
    int difficulty() const { return difficulty_; }
    void set_sound_length(std::function<double(const std::string& sound, int index)> f) { sound_length_ = std::move(f); }
    void set_bank_dir(std::string dir) { bank_dir_ = std::move(dir); }
    BankStore* bank(const std::string& name, int player);
    const std::map<std::string, BankStore>& banks() const { return banks_; }
    bool hidden(std::int64_t handle) const { return hidden_.count(handle) != 0; }
    std::size_t placed_not_created() const { return placed_not_created_; }

  private:
    void bind();
    sim::Unit* unit(std::int64_t handle);
    std::int64_t new_group(std::vector<std::int64_t> units);
    void scan_deaths();

    script::ScriptRuntime rt_;
    sim::World& world_;
    std::unordered_map<int, std::uint32_t> placed_to_world_;
    std::unordered_map<int, script::PointObj> points_;
    std::unordered_map<int, formats::MapRegion> regions_;
    std::vector<std::string> types_;
    std::vector<char> alive_;
    std::int64_t last_created_ = 0;
    std::int64_t last_created_group_ = 0;
    std::size_t deaths_seen_ = 0;
    std::size_t created_ = 0;
    int game_over_player_ = -1;
    int game_over_type_ = -1;
    struct GroupLoop {
        std::vector<std::int64_t> units;
        std::size_t at = 0;
    };
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> loops_;
    std::unordered_map<int, formats::PlacedCamera> cameras_;
    std::unordered_map<int, std::string> doodads_;
    std::set<std::int64_t> hidden_;
    std::size_t placed_not_created_ = 0;
    int difficulty_ = 2;
    std::function<double(const std::string&, int)> sound_length_;
    std::string bank_dir_;
    std::map<std::string, BankStore> banks_;
    std::int64_t last_bank_ = 0;
    struct Transmission {
        std::int64_t end_tick = 0;
    };
    std::vector<Transmission> transmissions_;
  public:
    struct Objective {
        std::string name;
        std::string description;
        int state = 0;
        bool primary = false;
        bool shown = true;
        bool destroyed = false;
    };
    const std::vector<Objective>& objectives() const { return objectives_; }

  private:
    std::vector<Objective> objectives_;
    void bind_presentation();
    void bind_banks();
    double sound_seconds(std::int64_t soundlink);
};

}

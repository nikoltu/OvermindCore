#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/campaign/bank_files.hpp"
#include "omc/campaign/conversation_state.hpp"
#include "omc/campaign/mission_pings.hpp"
#include "omc/campaign/sound_lengths.hpp"
#include "omc/formats/placed_objects.hpp"
#include "omc/formats/regions.hpp"
#include "omc/script/program.hpp"
#include "omc/script/runtime.hpp"
#include "omc/sim/world.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::data {
class Catalog;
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
    std::shared_ptr<ConversationStates> conversations;
    std::shared_ptr<SoundLengths> sounds;
    std::array<std::int32_t, 16> player_control{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    bool from_install = true;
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

struct OrderObj : script::Object {
    std::string ability;
    int cmd = 0;
    int kind = 0;
    double x = 0, y = 0;
    std::int64_t target = 0;
    int autocast = -1;
};

struct ActorObj : script::Object {
    std::string name;
    std::int64_t unit = 0;
    bool main = false;
    bool scope = false;
    std::int64_t created = 0;
    std::uint64_t point = 0;
    int doodad = 0;
    std::int64_t region = 0;
};

struct SpeakerRef {
    std::string unit;
    std::string model;
    std::string animation;
    bool found() const { return !unit.empty() || !model.empty(); }
};

struct SpeakerSourceObj : script::Object {
    SpeakerRef speaker;
};

struct UnitFilterObj : script::Object {
    std::uint32_t req[2] = {0, 0};
    std::uint32_t exc[2] = {0, 0};
};

void register_mission_objects(script::ObjectTypes& types);

class MissionScript {
  public:
    MissionScript(std::shared_ptr<const script::Program> program, sim::World& world,
                  const formats::PlacedObjects& objects, std::vector<formats::MapRegion> regions,
                  std::unordered_map<std::string, std::string> strings, std::uint64_t seed = 1);

    script::ScriptRuntime& runtime() { return rt_; }
    bool ui_frame_shown(int player, const char* frame_const, std::int64_t fallback) const;
    bool vision_disabled() const { return !vis_mask_on_ || !vis_fog_on_; }
    void set_ui_frame_visible(int player, std::int64_t frame, bool shown) { ui_frames_[std::int64_t(player) * 1000 + frame] = shown; }
    const script::ScriptRuntime& runtime() const { return rt_; }

    bool start();
    void step_to(std::int64_t tick);

    bool save_state(std::vector<std::uint8_t>& out, std::string& error) const;
    bool restore_state(const std::vector<std::uint8_t>& in, std::string& error);
    bool script_hash(std::uint64_t& out) const;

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
    void set_bank_files(std::shared_ptr<const BankFiles> files) { bank_files_ = std::move(files); }
    void set_bank_writes(bool on) {
        bank_writes_ = on;
        bank_rerun_ = bank_rerun_ || !on;
    }
    std::size_t bank_write_failures() const { return bank_write_failures_; }
    void set_map_from_install(bool v) { map_from_install_ = v; }
    bool map_from_install() const { return map_from_install_; }
    void attach(const MissionScriptLoad& ld);
    void set_conversations(std::shared_ptr<const ConversationStates> c) { conv_ = std::move(c); }
    int conversation_value(const std::string& key) const;
    bool ability_allowed(int player, const std::string& abil, int cmd) const;
    std::size_t revealers_enabled() const;
    BankStore* bank(const std::string& name, int player);
    const std::map<std::string, BankStore>& banks() const { return banks_; }
    bool hidden(std::int64_t handle) const { return hidden_.count(handle) != 0; }
    std::size_t placed_not_created() const { return placed_not_created_; }
    void set_catalog(const data::Catalog* c) { cat_ = c; }
    void set_height_lookup(std::function<double(double, double)> f) { height_ = std::move(f); }
    using AbilityOrder = std::function<bool(std::uint32_t unit, const std::string& abil, int cmd, std::uint32_t target,
                                            bool has_point, double x, double y, bool queued)>;
    void set_ability_order(AbilityOrder f) { ability_order_ = std::move(f); }
    using OrderReleased = std::function<void(std::uint32_t unit)>;
    void set_order_released(OrderReleased f) { order_released_ = std::move(f); }
    void release_orders(std::uint32_t unit) { if (order_released_) order_released_(unit); }
    using ActorMessage = std::function<bool(std::uint32_t unit, const std::string& actor, const std::string& message)>;
    void set_actor_message(ActorMessage f) { actor_message_ = std::move(f); }
    using PointModelCreate = std::function<std::uint64_t(const std::string& model)>;
    using PointModelSend = std::function<bool(std::uint64_t id, const std::string& message)>;
    using DoodadMessage = std::function<std::size_t(const std::vector<int>& ids, const std::string& message)>;
    void set_point_model(PointModelCreate create, PointModelSend send) {
        point_create_ = std::move(create);
        point_send_ = std::move(send);
    }
    void set_doodad_message(DoodadMessage f) { doodad_message_ = std::move(f); }
    void set_player_offset(int offset) { player_offset_ = offset; }
    int world_player(int script_player) const { return script_player - player_offset_; }
    int script_player(int world_player) const { return world_player + player_offset_; }
    const formats::MapRegion* map_region(int id) const {
        const auto it = regions_.find(id);
        return it == regions_.end() ? nullptr : &it->second;
    }
    struct CameraRequest {
        double x = 0, y = 0;
        std::uint64_t seq = 0;
    };
    const CameraRequest& camera_request() const { return camera_; }
    int game_over_outcome() const;

    struct WorldStats {
        std::size_t units_from_data = 0;
        std::size_t orders_issued = 0;
        std::size_t orders_unmapped = 0;
        std::size_t ability_orders = 0;
        std::size_t ability_orders_refused = 0;
        std::size_t orders_not_carried = 0;
        std::size_t actor_calls = 0;
        std::size_t actor_messages_applied = 0;
        std::size_t actor_messages_dropped = 0;
        std::size_t point_models_created = 0;
        std::size_t point_messages_sent = 0;
        std::size_t doodad_messages_sent = 0;
        std::size_t doodad_targets = 0;
        std::size_t named_actor_unresolved = 0;
        std::size_t behaviors_added = 0;
        std::size_t behaviors_applied = 0;
        std::size_t behaviors_removed = 0;
        std::size_t weapons_enabled = 0;
        std::size_t wanders_started = 0;
        std::size_t waves_formed = 0;
        std::size_t wave_units = 0;
        std::size_t wave_missing = 0;
        std::size_t wave_trained = 0;
        std::size_t larva_halls = 0;
        std::size_t revealers_applied = 0;
        std::size_t autocasts_set = 0;
        std::size_t autocasts_refused = 0;
        std::size_t autocasts_fired = 0;
        std::size_t placed_burrowed = 0;
    };
    const WorldStats& world_stats() const { return wstats_; }
    struct OrderedUnit {
        std::int64_t handle = 0;
        double x = 0, y = 0;
        std::int64_t tick = 0;
        std::string ability;
    };
    const std::vector<OrderedUnit>& ordered_units() const { return ordered_; }
    struct Wave {
        int player = 0;
        std::vector<std::int64_t> units;
        bool has_target = false;
        double tx = 0, ty = 0;
        std::int64_t tick = 0;
    };
    const std::vector<Wave>& waves() const { return waves_; }
    const std::map<std::string, std::size_t>& actor_messages() const { return actor_msgs_; }

  private:
    void bind();
    sim::Unit* unit(std::int64_t handle);
    std::int64_t new_group(std::vector<std::int64_t> units);
    void note_unsupported(const std::string& what);
    std::set<std::string> unsupported_;
    bool carries_ability(const sim::Unit& u, const std::string& lower_name) const;
    void scan_deaths();
    void scan_regions();
    void scan_unit_events();
    void scan_cargo();
    void scan_autocast();
    void scan_handicap();
    void convert_placed_burrowed();
    void enable_placed_larvae();
    struct HandicapSeen {
        bool init = false;
        std::int32_t type_id = -1;
        sim::Fixed base_hp{}, base_sh{}, set_hp{}, set_sh{};
    };
    std::map<int, int> handicap_;
    std::map<int, std::int64_t> supply_limits_;
    bool in_step_ = false;
    struct StepGuard {
        bool& flag;
        bool before;
        explicit StepGuard(bool& f) : flag(f), before(f) { f = true; }
        ~StepGuard() { flag = before; }
    };
    struct StateAccess;
    std::vector<HandicapSeen> handicap_seen_;
    struct Autocast {
        std::string ability;
        double range = 0.0;
        std::uint32_t req_attr = 0, exc_attr = 0;
        std::uint8_t req_plane = 0, exc_plane = 0;
        bool visible = false;
        std::vector<std::string> not_types;
    };
    std::map<std::uint32_t, Autocast> autocast_;
    std::vector<std::uint32_t> cargo_holder_;
    std::map<std::string, std::size_t> unit_event_fires_;
    std::vector<std::vector<std::int8_t>> region_state_;
    std::size_t region_fires_ = 0;

  public:
    std::size_t region_events_fired() const { return region_fires_; }
    int handicap(int world_player) const {
        auto it = handicap_.find(world_player);
        return it == handicap_.end() ? 100 : it->second;
    }
    std::size_t unit_events_fired(const std::string& event) const {
        auto it = unit_event_fires_.find(event);
        return it == unit_event_fires_.end() ? 0 : it->second;
    }

  private:

    script::ScriptRuntime rt_;
    sim::World& world_;
    std::unordered_map<int, std::uint32_t> placed_to_world_;
    std::unordered_map<int, script::PointObj> points_;
    std::unordered_map<int, formats::MapRegion> regions_;
    std::vector<std::string> types_;
    std::vector<char> alive_;
    std::int64_t last_created_ = 0;
    std::int64_t last_created_group_ = 0;
    std::int64_t last_cargo_ = 0;
    int player_offset_ = 0;
    CameraRequest camera_;
    std::map<std::string, std::int64_t> const_cache_;
    std::int64_t script_const(const std::string& name, std::int64_t fallback);
    void sync_stance(std::int64_t a, std::int64_t b);
    std::int64_t last_cargo_group_ = 0;
    void bind_cargo();
    std::size_t deaths_seen_ = 0;
    std::size_t created_ = 0;
    int game_over_player_ = -1;
    int game_over_type_ = -1;
    struct GroupLoop {
        std::vector<std::int64_t> units;
        std::size_t at = 0;
        std::size_t depth = 0;
        int fn = -1;
    };
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> loops_;
    std::vector<GroupLoop>& thread_loops(const script::Thread& t);
    std::unordered_map<int, formats::PlacedCamera> cameras_;
    std::unordered_map<int, std::string> doodads_;
    std::unordered_map<int, std::array<float, 2>> doodad_pos_;
    PointModelCreate point_create_;
    PointModelSend point_send_;
    DoodadMessage doodad_message_;
    std::set<std::int64_t> hidden_;
    std::size_t placed_not_created_ = 0;
    int difficulty_ = 2;
    std::function<double(const std::string&, int)> sound_length_;
    std::string bank_dir_;
    std::shared_ptr<const BankFiles> bank_files_;
    bool bank_writes_ = true;
    std::size_t bank_write_failures_ = 0;
    bool bank_rerun_ = false;
    std::map<std::string, std::string> rerun_banks_;
    std::set<std::string> banks_compared_;
    bool read_bank(const std::string& name, int player, std::string& xml);
    void write_bank(const BankStore& b);
    bool map_from_install_ = true;
    std::map<std::string, BankStore> banks_;
    std::int64_t last_bank_ = 0;
    struct Transmission {
        std::int64_t end_tick = 0;
        std::int64_t start_tick = 0;
        std::string speaker;
        std::string text;
        SpeakerRef portrait;
    };
    std::vector<Transmission> transmissions_;
    SpeakerRef speaker_from_args(const script::NativeCall& c, int first, int last) const;
    MissionPings pings_;
    std::shared_ptr<SoundLengths> sounds_;
    std::string transmission_line(const std::string& sound, const std::string& given, std::string& speaker) const;
  public:
    struct Caption {
        std::string speaker;
        std::string text;
        SpeakerRef portrait;
        std::int64_t start_tick = 0;
    };
    bool caption(Caption& out) const;
    std::vector<Caption> captions() const;
    SpeakerRef conversation_speaker(const std::string& character) const;
    MissionPings& pings() { return pings_; }
    const MissionPings& pings() const { return pings_; }
    std::size_t transmissions_with_text() const;
    std::vector<std::string> overlay_lines() const;
    struct Objective {
        std::string name;
        std::string description;
        int state = 0;
        bool primary = false;
        bool shown = true;
        bool destroyed = false;
    };
    const std::vector<Objective>& objectives() const { return objectives_; }
    struct VictoryPanel {
        bool shown = false;
        int credits = -1;
        std::map<std::string, std::string> text;
        std::vector<std::pair<std::string, std::string>> stats;
        std::vector<std::string> tracked;
        std::vector<std::string> achievements;
    };
    const VictoryPanel& victory_panel() const { return victory_panel_; }
    struct Transition {
        std::string next_map;
        std::string loading_image;
        std::string loading_title, loading_subtitle, loading_body, loading_help;
    };
    const Transition& transition() const { return transition_; }
    struct Presentation {
        bool cinematic = false;
        int ui_mode = 2;
        int ui_mode_from = 2;
        std::int64_t mode_start = 0, mode_end = 0;
        double fade_from = 0.0, fade_to = 0.0;
        std::int64_t fade_start = 0, fade_end = 0;
        double fade_r = 0.0, fade_g = 0.0, fade_b = 0.0;
        bool world_visible = true;
        bool cursor_visible = true;
        double letterbox(std::int64_t tick) const;
        double fade(std::int64_t tick) const;
        bool console_shown(std::int64_t tick) const;
    };
    const Presentation& presentation() const { return presentation_; }
    struct Music {
        std::string soundtrack;
        std::string fallback;
        bool paused = false;
        int continuous = -1;
        std::uint64_t seq = 0;
        std::size_t plays = 0;
        std::size_t stops = 0;
    };
    const Music& music() const { return music_; }
    std::size_t units_paused() const;
    bool skippable() const;
    bool skip_cinematic();
    std::size_t cinematics_skipped() const { return skips_; }
    void observe_selection(int script_player, const std::vector<std::int64_t>& handles);
    const std::vector<std::int64_t>& selection(int script_player) const;
    std::uint64_t selection_seq() const { return selection_seq_; }

  private:
    std::vector<Objective> objectives_;
    void bind_presentation();
    void bind_banks();
    void bind_data();
    void bind_world();
    void bind_waves();
    void bind_revealers();
    const std::vector<std::string>& default_behaviors(const std::string& type);
    int& behavior_count(std::int64_t handle, const std::string& name);
    const data::Catalog* cat_ = nullptr;
    std::function<double(double, double)> height_;
    AbilityOrder ability_order_;
    OrderReleased order_released_;
    ActorMessage actor_message_;
    std::int64_t last_actor_ = 0;
    std::string last_site_;
    WorldStats wstats_;
    std::vector<OrderedUnit> ordered_;
    std::vector<Wave> waves_;
    std::map<std::string, std::size_t> actor_msgs_;
    std::unordered_map<std::string, std::vector<std::string>> default_behaviors_;
    std::map<std::pair<std::int64_t, std::string>, int> behaviors_;
    std::unordered_map<std::string, sim::EffectRef> beh_refs_;
    std::unordered_map<std::string, sim::Unit> type_protos_;
    struct WaveAdd {
        int difficulty = 0;
        int count = 0;
        std::string type;
    };
    std::vector<WaveAdd> wave_adds_;
    struct WaveSetup {
        std::vector<std::pair<double, double>> waypoints;
        int target_kind = 0;
        double tx = 0, ty = 0;
        std::int64_t target_unit = 0;
        std::vector<int> target_players;
        std::vector<std::int64_t> use_units;
    };
    std::map<int, WaveSetup> wave_setup_;
    std::set<std::int64_t> in_wave_;
    struct PendingWave {
        Wave w;
        std::vector<std::pair<double, double>> legs;
        std::map<std::string, int> need;
        std::int64_t deadline = 0;
    };
    std::vector<PendingWave> pending_waves_;
    void dispatch_wave(Wave w, const std::vector<std::pair<double, double>>& legs);
    int train_for_wave(int player, const std::string& type, int n);
    void step_waves();
    std::shared_ptr<const ConversationStates> conv_;
    std::unordered_map<std::string, int> conv_values_;
    std::set<std::string> tech_disallowed_;
    std::map<std::string, int> upgrade_levels_;
    struct Revealer {
        int player = 0;
        std::int64_t region = 0;
        bool enabled = true;
        bool destroyed = false;
        int world_id = -1;
    };
    std::vector<Revealer> revealers_;
    bool vis_mask_on_ = true;
    bool vis_fog_on_ = true;
    std::int64_t create_revealer(int script_player, std::int64_t region);
    std::vector<std::pair<std::int64_t, std::int64_t>> timed_reveals_;
    void expire_reveals();
    std::size_t waves_sent_ = 0;
    std::array<std::int32_t, 16> player_control_{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::map<std::int64_t, bool> ui_frames_;
    VictoryPanel victory_panel_;
    Transition transition_;
    Presentation presentation_;
    Music music_;
    void bind_music();
    std::map<int, std::vector<std::int64_t>> selections_;
    std::uint64_t selection_seq_ = 0;
    std::map<std::pair<std::uint32_t, int>, double> prop_seen_;
    void bind_cinematic();
    struct Skippable {
        std::uint32_t thread = 0;
        std::size_t depth = 0;
        int fn = -1;
        std::int64_t on_skip = 0;
        bool test_conds = false;
    };
    Skippable skippable_;
    std::size_t skips_ = 0;
    void scan_properties();
    void fire_selected(int script_player, std::int64_t handle, bool state);
    std::map<std::int64_t, bool> alliances_;
    std::map<std::int64_t, bool> player_states_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> custom_values_;
    std::map<std::pair<std::int64_t, std::string>, std::int64_t> table_instance_;
    double sound_seconds(std::int64_t soundlink);
};

}

#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/campaign/ai_settings.hpp"
#include "omc/campaign/wave_types.hpp"
#include "omc/campaign/order_refusals.hpp"
#include "omc/campaign/town_marks.hpp"
#include "omc/campaign/camera_steps.hpp"
#include "omc/campaign/ground_state.hpp"
#include "omc/campaign/portraits.hpp"
#include "omc/campaign/text_tags.hpp"
#include "omc/campaign/texture_defs.hpp"
#include "omc/campaign/story_panels.hpp"
#include "omc/campaign/bank_files.hpp"
#include "omc/campaign/reward_note.hpp"
#include "omc/campaign/run_report.hpp"
#include "omc/campaign/conversation_state.hpp"
#include "omc/campaign/dialog_system.hpp"
#include "omc/campaign/hub_view_state.hpp"
#include "omc/campaign/room_state.hpp"
#include "omc/campaign/screen_marks.hpp"
#include "omc/campaign/mission_data_state.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/mission_pings.hpp"
#include "omc/campaign/order_object.hpp"
#include "omc/campaign/sound_lengths.hpp"
#include "omc/formats/placed_objects.hpp"
#include "omc/formats/regions.hpp"
#include "omc/rules/ability.hpp"
#include "omc/rules/player_catalog.hpp"
#include "omc/script/program.hpp"
#include "omc/script/runtime.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world_state.hpp"
#include "omc/rules/command_links.hpp"

namespace omc::sim {
class World;
}

namespace omc::casc {
class Storage;
}

namespace omc::data {
class Catalog;
}

namespace omc::campaign {

script::NativeFn traced_dialog_call(const char* name, script::NativeFn fn);

std::vector<std::string> mission_script_roots(const casc::Storage& store, const std::string& map_prefix);

class ConversationDefs;
struct ConversationCue;
class ScriptSounds;
struct ScriptSoundSource;

struct MissionScriptLoad {
    std::string map;
    std::vector<std::string> roots;
    script::ScriptBundle bundle;
    script::CompileResult compiled;
    std::unordered_map<std::string, std::string> trigger_strings;
    std::vector<formats::MapRegion> regions;
    std::size_t game_strings = 0;
    std::shared_ptr<ConversationStates> conversations;
    std::shared_ptr<ConversationDefs> talk_defs;
    std::shared_ptr<SoundLengths> sounds;
    std::shared_ptr<TextureDefs> textures;
    std::array<std::int32_t, 16> player_control{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<std::int32_t, 16> player_start{};
    std::array<std::string, 16> player_race;
    std::array<int, 16> player_color{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<double, 4> playable{};
    bool from_install = true;
    bool room = false;
    bool ok() const { return bundle.errors.empty() && compiled.ok(); }
};

MissionScriptLoad load_mission_script(const casc::Storage& store, const std::string& map_prefix);

std::unordered_map<std::string, std::string> parse_trigger_strings(const std::vector<std::uint8_t>& txt);

struct RegionObj : script::Object {
    formats::MapRegion region;
    bool entire_map = false;
};
void move_region(formats::MapRegion& region, double x, double y);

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

struct BankObj : script::Object {
    std::string key;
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
    bool placed = false;
    bool found() const { return !unit.empty() || !model.empty(); }
};

enum class MouseButton : std::uint8_t { Left = 1, Middle = 2, Right = 3, SideBack = 4, SideForward = 5 };

constexpr std::int64_t kGamePortrait = -1;
constexpr std::int64_t kPlanetPortrait = -2;

inline bool speaker_portrait_old() {
    static const bool old = std::getenv("OMC_SPEAKER_IN_VIEW_OLD") != nullptr;
    return old;
}

struct SpeakerSourceObj : script::Object {
    SpeakerRef speaker;
};

struct UnitFilterObj : script::Object {
    std::uint32_t req[2] = {0, 0};
    std::uint32_t exc[2] = {0, 0};
};

void register_mission_objects(script::ObjectTypes& types);

struct ScriptCall {
    std::string name;
    std::vector<std::int64_t> args;
    int second = 1;
};

std::vector<ScriptCall> parse_script_calls(const std::string& text);

struct HandicapSeen {
    bool init = false;
    std::int32_t type_id = -1;
    sim::Fixed base_hp{}, base_sh{}, set_hp{}, set_sh{};
    std::int32_t player = -1;
    std::uint64_t write_hp = 0, write_sh = 0, levels = 0;
};

struct ScriptScene {
    std::string path, camera;
    std::int64_t sound = 0;
    std::int64_t start_tick = 0;
    std::int64_t length = 0;
    std::uint64_t seq = 0;
};

struct WaveMaker {
    std::uint32_t id = 0;
    int minerals = 0, gas = 0;
    double time = 0;
    int batch = 1;
    bool from_larva = false;
};

class MissionScript {
  public:
    MissionScript(std::shared_ptr<const script::Program> program, sim::World& world,
                  const formats::PlacedObjects& objects, std::vector<formats::MapRegion> regions,
                  std::unordered_map<std::string, std::string> strings, std::uint64_t seed = 1);

    script::ScriptRuntime& runtime() { return rt_; }
    void see_tip(std::int64_t id, int player);
    bool ui_frame_shown(int player, const char* frame_const, std::int64_t fallback) const;
    bool vision_disabled() const { return !vis_mask_on_ || !vis_fog_on_; }
    bool ui_frame_named(int player, const char* frame_const) const;
    void set_ui_frame_visible(int player, std::int64_t frame, bool shown);
    const script::ScriptRuntime& runtime() const { return rt_; }

    bool start();
    void step_to(std::int64_t tick);

    bool save_state(std::vector<std::uint8_t>& out, std::string& error) const;
    std::vector<std::uint8_t> save_rest() const;
    bool restore_rest(const std::vector<std::uint8_t>& in);
    bool restore_state(const std::vector<std::uint8_t>& in, std::string& error);
    bool script_hash(std::uint64_t& out) const;
    bool write_state(std::vector<std::uint8_t>& out, std::string& error, bool with_screen) const;

    std::int64_t unit_handle(std::uint32_t world_id) const { return std::int64_t(world_id) + 1; }
    std::int64_t handle_for_placed(int placed_id) const;
    const std::string& unit_type(std::int64_t handle) const;
    static bool lofted_type_old();

    std::size_t units_created() const { return created_; }
    int game_over_player() const { return game_over_player_; }
    int game_over_type() const { return game_over_type_; }

    void set_difficulty(int d) { difficulty_ = d; }
    int difficulty() const { return difficulty_; }
    int next_difficulty() const { return next_difficulty_; }
    void note_conversation_played(const std::string& id) { ++conv_nodes_[id]; }
    int conversation_played(const std::string& id) const;
    void set_sound_length(std::function<double(const std::string& sound, int index)> f) { sound_length_ = std::move(f); }
    void set_bank_dir(std::string dir) { bank_dir_ = std::move(dir); }
    void set_bank_files(std::shared_ptr<const BankFiles> files) { bank_files_ = std::move(files); }
    void set_bank_writes(bool on);
    void hand_over_banks();
    std::vector<WrittenBank> banks_of_this_try() const;
    void take_back_banks();
    bool reward_ahead(MissionScript& copy, int difficulty, RewardNote& out) const;
    std::size_t bank_write_failures() const { return bank_write_failures_; }
    std::size_t purchases() const { return purchases_; }
    void attach(const MissionScriptLoad& ld);
    void set_conversations(std::shared_ptr<const ConversationStates> c) { conv_ = std::move(c); }
    int conversation_value(const std::string& key) const;
    BankStore* bank(const std::string& name, int player);
    const std::map<std::string, BankStore>& banks() const { return banks_; }
    bool hidden(std::int64_t handle) const { return hidden_.count(handle) != 0; }
    std::size_t placed_not_created() const { return placed_not_created_; }
    void set_catalog(const data::Catalog* c) { cat_ = c; }
    void set_height_lookup(std::function<double(double, double)> f) { height_ = std::move(f); }
    void set_ability_order(AbilityOrder f) { ability_order_ = std::move(f); }
    OrderRefusals& order_refusals() { return order_refusals_; }
    using CardAutocast = std::function<bool(std::uint32_t, const std::string&, bool)>;
    void set_card_autocast(CardAutocast f) { card_autocast_ = std::move(f); }
    void hold_ability_orders(bool on) { ability_orders_held_ = on; }
    bool give_ability_order(std::uint32_t unit, const std::string& abil, int cmd, std::uint32_t target, bool has_point, double x,
                            double y, bool queued);
    using AbilityNamer = std::function<std::string(std::uint32_t ability)>;
    void set_ability_namer(AbilityNamer f) { ability_namer_ = std::move(f); }
    using OrderReleased = std::function<void(std::uint32_t unit)>;
    void set_order_released(OrderReleased f) { order_released_ = std::move(f); }
    using AbilityBooker = std::function<void(std::uint32_t unit, const std::string& abil)>;
    void set_ability_booker(AbilityBooker f) { ability_booker_ = std::move(f); }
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
    using AttachPoint = std::function<bool(std::uint32_t unit, const std::string& name, double out[3])>;
    void set_attach_point(AttachPoint f) { attach_point_ = std::move(f); }
    using PlayerNamer = std::function<std::string(int world_player)>;
    void set_player_namer(PlayerNamer f) { player_name_ = std::move(f); }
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
        std::vector<std::pair<std::string, float>> values;
        std::int64_t model_unit = 0;
        std::string model_camera;
    };
    const CameraRequest& camera_request() const { return camera_; }
    const CameraSteps& camera_steps() const { return camera_steps_; }
    const std::string& story_lighting() const { return story_lighting_; }
    std::int64_t lighting_since() const { return lighting_since_; }
    std::int64_t lighting_ticks() const { return lighting_ticks_; }
    using TypeAnims = std::map<std::string, std::vector<std::pair<std::string, bool>>>;
    const TypeAnims& type_anims() const { return type_anims_; }
    std::uint32_t type_anim_seq() const { return type_anim_seq_; }
    bool talking() const;
    bool skip_talk(TalkSkip way = TalkSkip::Recorded), talk_by_line() const;
    std::optional<PortraitTalk> spoken_line() const;
    std::vector<PortraitTalk> take_coming_lines();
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
    bool campaign_ai(int script_player) const { return campaign_ai_.count(script_player) != 0; }
    bool ai_flag(int script_player, int flag) const;
    const std::map<std::string, std::size_t>& actor_messages() const { return actor_msgs_; }

  private:
    void bind();
    void bind_units();
    void bind_placed_regions();
    void bind_unit_queries();
    void bind_unit_groups();
    void bind_group_loops();
    sim::Unit* unit(std::int64_t handle);
    std::int64_t new_group(std::vector<std::int64_t> units);
    void note_unsupported(const std::string& what);
    void write_catalog(const char* native, const std::string& family, const std::string& entry, const std::string& path,
                       std::int64_t player, const std::string& value);
    std::set<std::string> unsupported_;
    void report_unbound();
    std::size_t unbound_reported_ = 0;
    bool carries_ability(const sim::Unit& u, const std::string& lower_name) const;
    void scan_deaths();
    void scan_regions();
    void scan_unit_events();
    bool damage_events() const;
    void raise_damages(const std::vector<sim::TapDamage>& damages);
    const std::string& damage_effect_name(const sim::TapDamage& d);
    std::map<std::uint32_t, std::string> effect_names_;
    std::map<std::string, std::string> weapon_effect_names_;
    void scan_cargo();
    void scan_autocast();
    struct Pickup {
        std::string ability;
        double range = 0.0;
        app::AutoCastFilter filter;
        bool need_user = false, removes = false;
        int minerals = 0, gas = 0;
        std::vector<std::string> not_types, texts;
    };
    struct Item {
        std::uint32_t unit = 0;
        std::int64_t ready = 0;
    };
    std::map<std::string, std::vector<Pickup>> pickups_;
    std::vector<Item> items_;
    std::size_t pickups_seen_ = 0;
    const std::vector<Pickup>& pickups_of(const std::string& type);
    void read_pickup_checks(const std::string& id, Pickup& p, int depth) const;
    void read_pickup_effect(const std::string& id, Pickup& p, int depth) const;
    std::uint32_t pickup_taker(const sim::Unit& item, const Pickup& p) const;
    void show_payment(const sim::Unit& item, const Pickup& p);
    void scan_pickups();
    void scan_handicap();
    void convert_placed_burrowed();
    void enable_placed_larvae();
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
    enum class RepairScan : std::uint8_t { Other, Done, OnCard };
    RepairScan scan_repair(std::uint32_t id, const Autocast& ac);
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
    std::map<int, bool> placed_absent_;
    std::unordered_map<int, script::PointObj> points_;
    std::unordered_map<int, formats::MapRegion> regions_;
    std::vector<std::string> types_;
    std::vector<char> alive_;
    std::vector<std::array<sim::Fixed, 3>> no_fly_;
    std::int64_t last_created_ = 0;
    std::int64_t last_created_group_ = 0;
    std::int64_t last_cargo_ = 0;
    int player_offset_ = 0;
    CameraRequest camera_;
    CameraSteps camera_steps_;
    void step_camera(CameraStep step);
    std::map<std::string, std::int64_t> const_cache_;
    std::int64_t script_const(const std::string& name, std::int64_t fallback);
    void sync_stance(std::int64_t a, std::int64_t b);
    std::int64_t last_cargo_group_ = 0;
    void bind_cargo();
    std::size_t deaths_seen_ = 0;
    std::size_t created_ = 0;
    int game_over_player_ = -1;
  public:
    struct Ending {
        bool called = false;
        bool left = false;
        std::string film;
        std::int64_t film_start = 0;
        std::int64_t film_end = 0;
        std::int64_t quiet_from = 0;
        bool empty() const { return !called && !left && film.empty(); }
    };

  private:
    int game_over_type_ = -1;
    Ending ending_;
    std::function<double(const std::string& path)> film_length_;
    double film_source_seconds(const script::NativeCall& c);
    bool film_in_portrait(std::int32_t portrait);
    static constexpr int kLeaveTicks = 4 * script::Vm::kTicksPerSecond;
    bool panel_handler_running(const char* event) const;
    void step_ending(std::int64_t tick);
    struct GroupLoop {
        std::vector<std::int64_t> units;
        std::size_t at = 0;
        std::size_t depth = 0;
        int fn = -1;
    };
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> loops_;
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> player_loops_;
    std::vector<GroupLoop>& thread_loops(const script::Thread& t, bool players = false);
    void bind_loops();
    struct IdleWait {
        std::uint32_t thread = 0;
        std::vector<std::int64_t> units;
        std::int64_t need = 0;
    };
    struct PlayedSound {
        std::int64_t start_tick = 0;
        std::int64_t length = 0;
    };
    std::vector<IdleWait> idle_waits_;
    std::vector<PlayedSound> played_sounds_;
    bool sound_played(std::int64_t id) const { return id > 0 && id <= std::int64_t(played_sounds_.size()); }
    bool idle_enough(const IdleWait& w) const;
    void step_idle_waits();
    void bind_waits();
    std::shared_ptr<ScriptSoundSource> sound_source_;
    std::shared_ptr<ScriptSounds> heard_;
    std::map<std::int64_t, std::int32_t> heard_ids_;
  public:
    using ScriptScene = campaign::ScriptScene;
    const ScriptScene& scene() const { return scene_; }
  private:
    ScriptScene scene_;
    DialogSystem dialogs_;
    std::int32_t subtitle_dialog_ = 0;
    void attach_sounds(const std::shared_ptr<SoundLengths>& lengths);
    void step_sounds(std::int64_t tick);
    void hear_sound(const std::string& native, script::NativeCall& c, std::int64_t played);
    void stop_heard(std::int64_t played, bool fade);
    void volume_heard(std::int64_t played, double volume);
    void bind_story_sounds();
    void bind_story_dialogs();
    void bind_hub_natives(); void bind_view_overrides();
    void bind_button_natives();
    HubViewState hub_;
    RoomState room_;
    void send_unit_click(std::uint32_t unit, int script_player);
    void step_held_click();
    std::vector<ScriptCall> dev_calls_;
    bool dev_calls_read_ = false;
    void developer_calls(std::int64_t tick);
    bool room_rules_ = true;
    std::map<std::string, script::NativeFn> room_natives_;
    struct LookPart {
        std::string group;
        double weight = 1.0;
        std::int64_t start_ticks = 0;
        std::int64_t stop_ticks = 0;
    };
    void bind_room(const char* name, script::NativeFn fn);
    double height_of(std::int64_t handle);
    void set_height(std::int64_t handle, double height, double seconds);
    void bind_look_natives();
    void bind_ground_natives();
    AttachPoint attach_point_;
    void bind_attach_native();
    void bind_room_natives();
    bool tell_film(std::int64_t unit, const std::string& msg);
    static std::int64_t room_ticks(double seconds) { return seconds > 0.0 ? std::int64_t(seconds * script::Vm::kTicksPerSecond + 0.5) : 0; }
    static inline const std::string kPortraitActor = "portrait#";
    bool tell_portrait(const std::string& actor, const std::string& msg);
    std::int64_t key_code(const std::string& key);
    bool key_matches(const script::EventReg& r, std::int64_t code, int modifiers, int script_player) const;
    std::int64_t mouse_code(MouseButton button) const;
    void seat_speaker(const std::string& speaker, std::int64_t portrait);
    bool speaker_seated(const std::string& speaker) const;
    std::vector<std::pair<std::string, std::int64_t>> line_cameras_of(const script::NativeCall& c) const;
    void show_line_camera(const ConversationCue& c, const std::map<std::string, std::int64_t>& cameras);
    void apply_camera_info(std::int64_t player, std::int64_t info, double seconds, double slow_part, bool to_target);
    bool any_player(std::int64_t player) const { return player < 0 || (player == 16 && new_events()); }
    bool new_events() const { return room_rules_ && !rt_.vm().first_run_version() && !native_switch("OMC_SCRIPT_ANY_PLAYER_OLD"); }
    std::vector<LookPart> look_parts(const std::string& name) const;
    bool look_target(std::int64_t actor, LookTarget& out);
    void start_look(std::int64_t unit, const std::string& name, const LookPart& part, const LookTarget& target);
    bool restore_parts(const std::vector<std::uint8_t>& in, std::string& error);
    MissionDataState data_;
    std::array<double, 4> playable_{};
    std::array<int, 16> map_color_{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    void bind_data_natives();
    void bind_board_natives();
    void bind_timer_window_natives();
    std::string catalog_family(std::int64_t catalog) const;
    std::vector<std::string> unit_ability_ids(std::int64_t handle);
    void leave_waves(std::int64_t handle);
    void bind_hub_view_natives();
    void bind_hub_scene_natives();
    void bind_screen_natives();
    void bind_loading_screens();
    void bind_campaign_progress();
    void delete_campaign_banks(int player); void remove_bank(BankStore& b); void drop_save_banks(); void note_save_bank(const std::string& file);
    void bind_character_sheet();
    void bind_moving_marks();
    void bind_scene_overlay();
    void bind_score_values();
    void count_score();
    void bind_sound_waits();
    void bind_help_tips(), bind_help_tutorials(), bind_help_extras();
    void note_music_start();
    void note_audience(const script::NativeCall& c), note_speaking_source(const script::NativeCall& c, std::int64_t source), note_speaking_line(std::int64_t source);
    PlayerMask people() const;
    void clear_transmissions(PlayerMask cleared);
    double link_seconds(const std::string& sound, int index);
    void step_hub_view();
    PlayerMask players_of(std::int64_t group) const;
    std::string external_or(const std::string& key, const char* otherwise) const;
    std::int32_t add_label(std::int32_t dialog, PlayerMask players, DialogItemType type, DialogAnchor anchor, int x, int y, int w, int h,
                           const std::string& text);
    void show_custom_dialog(PlayerMask players, int type, const std::string& title, const std::string& text, bool pause);
    void close_custom_dialog();
    bool custom_dialog_pressed(const DialogEvent& e);
    void step_dialogs();
    std::unordered_map<int, formats::PlacedCamera> cameras_;
    std::unordered_map<int, std::string> doodads_;
    std::unordered_map<int, std::array<float, 2>> doodad_pos_;
    PointModelCreate point_create_;
    PointModelSend point_send_;
    DoodadMessage doodad_message_;
    std::set<std::int64_t> hidden_;
    std::set<std::int64_t> unhighlightable_;
    std::set<std::int64_t> uncursorable_;
    std::size_t placed_not_created_ = 0;
    int difficulty_ = 2;
    std::function<double(const std::string&, int)> sound_length_;
    std::string bank_dir_;
    std::shared_ptr<const BankFiles> bank_files_;
    bool bank_writes_ = true;
    std::size_t bank_write_failures_ = 0, purchases_ = 0;
    bool bank_rerun_ = false;
    std::map<std::string, std::string> rerun_banks_, unwritten_banks_;
    std::set<std::string> banks_compared_;
    std::shared_ptr<const BankFiles> live_banks_;
    std::map<std::string, std::pair<bool, std::string>> written_banks_;
    bool save_banks_untouched(const BankFiles& stored) const;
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
        std::string sound;
    };
    std::vector<Transmission> transmissions_;
    void seat_lines();
    SpeakerRef window_face(std::size_t line) const;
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
        std::string sound;
        SpeakerRef window;
    };
    std::string voice_file(const std::string& sound) const;
    std::vector<SoundRead> voice_readers(const std::string& sound, int variation = 0) const;
    void prepare_sounds();
    SoundRead voice_reader(const std::string& sound) const {
        return [sounds = sounds_, sound] { return sounds ? sounds->bytes(sound, 0) : std::vector<std::uint8_t>(); };
    }
    const ScriptSounds* heard_sounds() const { return heard_.get(); }
    bool caption(Caption& out) const;
    std::vector<Caption> captions() const;
    const DialogSystem& dialogs() const { return dialogs_; }
    void dialog_input(const DialogInput& in);
    const HubViewState& hub_view() const { return hub_; }
    const RoomState& room_state() const { return room_; }
    bool room_rules() const { return room_rules_; }
    void set_room_rules(bool on);
    const MissionDataState& data_state() const { return data_; }
    std::vector<std::string> board_lines(int script_player) const;
    void chat_message(int script_player, const std::string& text);
    SpeakerRef conversation_speaker(const std::string& character) const;
    MissionPings& pings() { return pings_; }
    const NativeState& natives() const { return natives_; }
    NativeState& natives() { return natives_; }
    const GroundState& ground() const { return ground_; }
    std::uint64_t ground_seq() const { return ground_seq_; }
    double channel_volume(int script_player, int channel) const;
    bool start_location(int script_player, double& x, double& y) const;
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
    bool objective_shown(std::int64_t id, int player) const;
    struct VictoryPanel {
        bool shown = false;
        int credits = -1;
        std::map<std::string, std::string> text;
        std::vector<std::pair<std::string, std::string>> stats;
        std::vector<std::string> tracked;
        std::vector<int> tracked_at;
        std::vector<std::string> achievements;
        std::vector<std::string> awarded;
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
        double letterbox(double tick) const;
        void turn_to(int mode, std::int64_t now, std::int64_t ticks, bool jumps);
        double fade(double tick) const;
        bool console_shown(std::int64_t tick) const;
    };
    const Presentation& presentation() const { return presentation_; }
    const ScreenMarks& screen_marks() const { return marks_; }
    struct Planet {
        int id = 0;
        int state = 0;
        std::map<std::string, std::string> text;
    };
    struct PlanetPanel {
        bool created = false;
        std::vector<Planet> planets;
        int selected = 0;
        bool back_enabled = true;
        bool dismiss_enabled = true;
        int contact_state = 0;
        std::string background;
        std::string contact_model;
        std::uint32_t contact_tint = kNoTint; std::int64_t left_view = -1;
        static constexpr std::uint32_t kNoTint = 0xffffff;
    };
    const PlanetPanel& planet_panel() const { return planet_panel_; }
    bool launch_planet(int planet, int difficulty);
    bool planet_panel_shown() const;
    bool panel_frame_shown(const char* frame_const, std::int64_t fallback) const;
    bool cancel_planet_panel();
    bool question_open() const { return hub_.custom_dialog.dialog != 0; }
    bool question_holds_time(int player) const;
    std::int32_t question_dialog() const { return hub_.custom_dialog.dialog; }
    bool select_planet(int planet);
    bool press_planet_contact();
    bool planet_panel_ready(); void note_window_left();
    void leave_story();
    bool bank_changed(const BankStore& b);
    void keep_room_banks();
    bool leave_room_window(std::int32_t script_player);
    const StoryPanels& story_panels() const { return story_; }
    StoryPanel story_panel_shown() const; bool window_lost(std::int64_t frame) const;
    bool victory_panel_heard(bool again) const;
    bool leave_victory_panel(bool again, int difficulty);
    const Ending& ending() const { return ending_; }
    bool ending_open() const { return ending_.left && !ending_.called && game_over_player_ < 0; }
    bool ending_film_shown() const, ending_film_held() const;
    bool skip_ending_film();
    void close_ending();
    bool credits_shown() const;
    bool raise_credits_finished(int script_player);
    void set_film_length(std::function<double(const std::string& path)> f) { film_length_ = std::move(f); }
    bool story_input(StoryPanel panel, StoryAction action, std::int32_t entry, int value);
    const TextTags& text_tags() const { return tags_; }
    const Portraits& portraits() const { return *portraits_; }
    std::int32_t subtitle_dialog() const { return subtitle_dialog_; }
    std::set<std::uint32_t> speaking_units(int script_player) const;
    bool unit_cursorable(std::uint32_t unit) const { return uncursorable_.empty() || uncursorable_.count(unit_handle(unit)) == 0; }
    std::string unit_cursor(std::uint32_t unit) const {
        const auto it = unit_cursors_.find(unit);
        return it == unit_cursors_.end() ? std::string() : it->second;
    }
    bool wants_unit_click(std::uint32_t unit, int script_player) const;
    bool wants_unit_highlight(std::uint32_t unit, int script_player) const;
    void raise_unit_click(std::uint32_t unit, int script_player);
    bool click_handler_running(std::int64_t unit = 0, int script_player = 0) const;
    bool click_must_wait(std::uint32_t unit, int script_player) const;
    void raise_abort_mission(int script_player);
    void raise_load_done(), raise_save(bool done); void portrait_loaded(const PortraitReport& in); void step_portrait_waits(std::int32_t loaded = 0); bool wait_for_portrait(script::NativeCall& c);
    void raise_movie_marker(int script_player, const std::string& name);
    std::vector<std::string> awaited_markers(bool all = false) const;
    bool raise_film_over(int script_player, std::int32_t unit = 0, std::int32_t mark = 0, const std::string& name = {});
    static constexpr int kKeyShift = 1, kKeyControl = 2, kKeyAlt = 4, kKeyUp = 8, kKeySpent = 16;
    bool wants_key(const std::string& key, int modifiers, int script_player);
    bool wants_mouse(MouseButton button, bool down, int script_player) const;
    bool wants_look(double x, double y) const;
    void player_look(double x, double y);
    void raise_mouse(MouseButton button, bool down, int script_player);
    void raise_key(const std::string& key, int modifiers, int script_player);
    bool wants_button(const std::string& face, int script_player) const;
    void raise_button(const std::string& face, int script_player);
    bool button_lit(int script_player, const std::string& face, const std::string& ability, int index) const;
    void raise_unit_highlight(std::uint32_t unit, int script_player, bool state);
    struct Music {
        std::string soundtrack;
        std::string fallback;
        bool paused = false, fade = false;
        int continuous = -1;
        std::uint64_t seq = 0;
        std::size_t plays = 0;
        std::size_t stops = 0;
        int cue = -1, fallback_cue = -1;
    };
    const Music& music() const { return music_; }
    const Ambience& ambience() const { return hub_.screens.ambience; }
    Ambience& ambience_track() { return hub_.screens.ambience; }
    std::size_t units_paused() const;
    bool skippable() const;
    std::string skippable_name() const;
    bool skip_cinematic();
    std::size_t cinematics_skipped() const { return skips_; }
    void observe_selection(int script_player, const std::vector<std::int64_t>& handles);
    const std::vector<std::int64_t>& selection(int script_player) const;
    std::uint64_t selection_seq() const { return selection_seq_; }

  private:
    std::vector<Objective> objectives_;
    ScreenMarks marks_;
    void show_objective(std::int64_t id, PlayerMask players, bool on);
    void show_message(PlayerMask players, std::int64_t area, const std::string& text);
    void bind_presentation();
    void bind_transmissions();
    void bind_scenes();
    void bind_objectives();
    void bind_banks();
    void bind_bank_files();
    void bind_bank_sections();
    void bind_bank_values();
    BankStore* bank_store(std::int64_t handle);
    void bind_data();
    void bind_conversation_data();
    void bind_tech_tree();
    void bind_vision();
    void bind_small_values();
    void bind_regions();
    void bind_victory_panel();
    void bind_player_states();
    void bind_unit_values();
    void bind_transmission_ends();
    void bind_unit_states();
    bool pause_hidden_old() const;
    void pause_alone(sim::Unit& u, bool on);
    void pause_with_all(sim::Unit& u, bool on);
    void bind_progress();
    void bind_panels();
    void pick_planet(int id);
    bool panel_portrait_model(std::int64_t portrait, const std::string& model);
    bool panel_portrait_tint(std::int64_t portrait, const DialogColor& color);
    void bind_story_panels();
    void bind_store_panel();
    void bind_research_panel();
    void bind_troop_panel();
    void bind_report_panel();
    void bind_victory_events();
    void bind_story_overlay();
    void bind_story_tags();
    void bind_story_portraits();
    void bind_story_controls();
    void step_story_overlay();
    TextTags tags_;
    PortraitLengths portrait_lengths_;
    std::unique_ptr<Portraits> portraits_ = std::make_unique<Portraits>(portrait_lengths_);
    std::map<std::string, std::int32_t> hookups_;
    std::map<std::uint32_t, std::string> unit_cursors_;
    std::int32_t hookup_dialog_ = 0;
    StoryPanels story_;
    std::vector<std::pair<int, std::string>> store_categories_;
    std::map<std::int32_t, int> store_group_category_;
    std::int64_t story_closed_at_ = -1;
    std::map<int, int> store_category_states_;
    void refresh_store_group(std::int32_t group);
    void refresh_store_category(std::int64_t category);
    int store_category_of(std::int32_t group) const;
    Planet* planet(std::int64_t id);
    std::int64_t panel_frame(const char* frame_const, std::int64_t fallback) const;
    PlanetPanel planet_panel_;
    int panel_difficulty_ = 0;
    std::string story_lighting_;
    std::int64_t lighting_since_ = 0, lighting_ticks_ = 0;
    void change_lighting(const std::string& id, double seconds);
    void bind_story_view();
    void bind_story_anims();
    struct Talk;
    std::shared_ptr<Talk> talk_;
    std::shared_ptr<const ConversationDefs> talk_defs_;
    std::shared_ptr<const TextureDefs> textures_;
    void bind_talk();
    void step_talk(std::int64_t tick);
    void write_talk(script::StateWriter& w) const;
    bool read_talk(script::StateReader& r);
    void set_conversation_value(const std::string& key, int value);
    TypeAnims type_anims_;
    std::uint32_t type_anim_seq_ = 0;
    int planet_ids_ = 0;
    std::map<std::string, int> conv_nodes_;
    int next_difficulty_ = 0;
    std::map<std::string, std::string> saved_banks_;
    void bind_world();
    void bind_player_properties();
    void bind_unit_creation();
    void leave_no_fly_zones(sim::Unit& u) const;
    void bind_unit_properties();
    void bind_unit_behaviors();
    void bind_orders();
    void bind_unit_orders();
    void bind_actors();
    void bind_actor_messages();
    void bind_unit_event_values();
    script::Value new_actor(const std::string& name, std::int64_t unit, bool main, bool scope);
    std::int64_t actor_unit(std::int64_t handle) const;
    void tell_actor(std::int64_t unit, const std::string& name, const std::string& msg);
    script::Value send_wave(script::NativeCall& c);
    void bind_waves();
    void bind_revealers();
    const std::vector<std::string>& default_behaviors(const std::string& type);
    int& behavior_count(std::int64_t handle, const std::string& name);
    std::int64_t held_behavior(std::int64_t handle, const std::string& name);
    bool unit_values_old() const;
    bool cloaked_by(const sim::Unit& u, const std::string& name) const;
    const data::Catalog* cat_ = nullptr;
    std::function<double(double, double)> height_;
    AbilityOrder ability_order_;
    OrderRefusals order_refusals_;
    CardAutocast card_autocast_;
    bool ability_orders_held_ = false;
    AbilityNamer ability_namer_;
    std::string order_ability(const sim::Unit& u, const sim::Order& o) const;
    OrderReleased order_released_;
    AbilityBooker ability_booker_;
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
    void dispatch_wave(Wave w, const std::vector<std::pair<double, double>>& legs, const LiveWave* from = nullptr);
    int train_for_wave(int player, const std::string& type, int n, std::uint32_t* paid_at = nullptr, std::int64_t in_ticks = -1, const RebuildMark* post = nullptr);
    std::vector<WaveMaker> wave_makers(int side, const std::string& type) const;
    void step_waves();


    static constexpr int kHuntTarget = 4;

    using WaveEscort = campaign::WaveEscort;
    using WavePlan = campaign::WavePlan;
    using WaveGoal = campaign::WaveGoal;
    using LiveWave = campaign::LiveWave;
    using GuardKind = campaign::GuardKind;
    using WaveStage = campaign::WaveStage;
    std::set<int> campaign_ai_;
    std::map<int, std::pair<sim::Fixed, sim::Fixed>> wave_gather_;
    std::map<int, WavePlan> wave_plans_;
    std::vector<LiveWave> live_waves_;
    bool wave_life() const;
    bool waves_empty() const { return campaign_ai_.empty() && wave_gather_.empty() && wave_plans_.empty() && live_waves_.empty(); }
    bool last_parts_empty() const { return waves_empty() && rebuild_.empty() && town_empty(); }
    void bind_campaign_ai();
    std::map<int, AiSettings> ai_settings_;
    void bind_ai_settings();
    void apply_ai_targets();
    void bind_ai_answers();
    void bind_harvest();
    void step_harvest();
    bool town_free(const sim::Unit& u) const;
    void bind_wave_life();
    void bind_wave_escorts();
    void bind_wave_handles();
    WaveSetup& new_wave_target(int player);

    void bind_wave_members();
    GuardKind guard_kind(std::int64_t handle) const;
    std::vector<std::int64_t> wave_candidates(const LiveWave& w, const std::string& type, WaveStage stage, bool guards) const;
    void take_for_wave(LiveWave& w, std::int64_t handle, const std::string& type);
    bool gather_call(const LiveWave& w, std::int64_t handle) const;
    bool wave_is_hit(const LiveWave& w) const;
    void fill_wave(LiveWave& w);
    bool by_gathering(const LiveWave& w, std::int64_t handle) const;
    bool late_training_old() const;
    void cancel_late_training();
    bool escort_over(const LiveWave& w) const;
    bool wave_over(const LiveWave& w) const;
    void end_escort_waves();
    bool wave_can_use(int player, std::uint32_t id, bool rebuilt_too = false) const;
    bool in_live_wave(const LiveWave& w, std::int64_t handle) const;
    void join_wave(LiveWave& w, std::int64_t handle);
    void prune_wave(LiveWave& w);
    bool unit_fights(const sim::Unit& u) const;
    bool wave_order(std::int64_t handle, sim::OrderType type, sim::Fixed x, sim::Fixed y, bool queued);
    script::Value plan_wave(script::NativeCall& c);
    void pick_for_wave(LiveWave& w, WaveStage stage);
    bool wave_gathered(const LiveWave& w) const;
    void send_to_gathering(const LiveWave& w, std::int64_t handle);
    void keep_gathering(const LiveWave& w);
    friend struct WaveTiming; bool wave_leaves_now(const LiveWave& w);
    bool wave_due(const LiveWave& w); bool wave_raises(const LiveWave& w); bool wave_grows(const LiveWave& w) const;
    bool wave_rises(const LiveWave& w);
    void launch_wave(LiveWave& w);
    bool next_wave_goal(LiveWave& w);
    void renew_wave_goal(LiveWave& w);
    void bind_wave_hunt();
    void hunt_group(LiveWave& w);
    void keep_hunted_groups(std::vector<std::int64_t>& ids) const;
    void step_escorts(LiveWave& w, bool leaving = false);
    void step_sent_wave(LiveWave& w);
    void step_live_waves();
    bool raise_unit(std::uint32_t id);
    void step_own_units(), step_thinking();
    void cover_need(int player, const std::map<std::string, int>& need, std::map<int, std::unordered_map<std::string, int>>& coming,
                    std::int64_t in_ticks = -1);
    void train_missing();
    enum class RebuildState : std::uint8_t { Standing, Waiting, Ordered, Called, Over };
    std::vector<RebuildMark> rebuild_;
    std::set<std::int64_t> rebuilt_units_; GuardCounts guard_counts_; std::shared_ptr<data::Production> guard_makers_; friend struct GuardPosts;
    void record_rebuild(const formats::PlacedUnit& pu, std::uint32_t id);
    void note_rebuild_death(std::int64_t handle);
    void note_rebuild_trained(const std::vector<sim::TapCreated>& made);
    void step_rebuild();
    std::int64_t rebuilt_at_site(const RebuildMark& m) const;
    void bind_rebuilt(RebuildMark& m, std::int64_t handle);
    bool rebuild_under_way(const RebuildMark& m) const;
    bool rebuild_place_threatened(const RebuildMark& m) const;
    bool order_rebuild(std::size_t at);
    bool order_building(RebuildMark& m);
    bool order_training(std::size_t at);
    std::map<int, TownRadii> town_radii_;
    std::map<std::int64_t, std::int64_t> town_hits_;
    std::map<std::int64_t, TownCall> town_calls_;
    bool town_empty() const { return town_radii_.empty() && town_hits_.empty() && town_calls_.empty(); }
    void bind_town();
    void note_town_hit(std::uint32_t attacker, std::uint32_t target);
    void step_town();
    TownRadii town_radii(int player) const;
    bool town_can_use(int player, std::uint32_t id, bool repairs = false) const;
    bool town_enemy_near(int player, sim::Fixed x, sim::Fixed y, sim::Fixed reach) const;
    void step_town_calls();
    void call_defenders(std::int64_t victim, std::int64_t attacker);
    bool under_attack(std::uint32_t id) const;
    bool worker_repairs(const std::string& type) const;
    void send_repairs();
    void leave_out_rebuilt(int player, std::unordered_map<std::string, int>& due) const;
    std::shared_ptr<const ConversationStates> conv_;
    std::unordered_map<std::string, int> conv_values_;
    std::set<std::string> tech_disallowed_;
    std::unique_ptr<std::vector<rules::SuppressedCommand>> suppressed_;
    void open_suppressed(int player);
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
    std::size_t waves_sent_ = 0; friend class RunReport; std::shared_ptr<RunReport> run_report_;
    std::array<std::int32_t, 16> player_control_{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::map<std::int64_t, bool> ui_frames_;
    std::set<std::int64_t> ui_frames_named_;
    VictoryPanel victory_panel_;
    Transition transition_;
    Presentation presentation_;
    Music music_;
    void bind_music();
    NativeState natives_;
    StepCasts step_casts_;
    GroundState ground_;
    std::uint64_t ground_seq_ = 0;
    std::array<std::int32_t, 16> player_start_{};
    std::array<std::string, 16> player_race_;
    void bind_natives();
    void bind_play_natives();
    void bind_effect_natives();
    void bind_damage_natives();
    void bind_spawn_point_native();
    sim::EffectRef script_effect(const std::string& id);
    void run_script_effect(std::int64_t player, const std::string& id, sim::EffectContext ctx);
    void scan_unit_creations();
    void scan_unit_targets();
    void add_charge_used(std::int64_t handle, const std::string& ability, std::int64_t used);
    void spend_ability(std::int64_t handle, const std::string& ability, std::int64_t location);
    void bind_ping_natives();
    void bind_unit_natives();
    void bind_view_natives();
    void bind_text_natives();
    void bind_ai_natives();
    void bind_ai_filter_natives();
    void bind_event_natives();
    void bind_more_unit_natives();
    void bind_height_natives();
    void bind_more_player_natives();
    PlayerNamer player_name_;
    void bind_sight_natives();
    void move_attached_regions();
    void bind_time_natives();
    std::int64_t mission_time() const;
    void bind_sound_mute();
    void bind_small_natives();
    bool mute_heard(int player, int channel, bool muted), level_heard(int player, int channel, double volume, double seconds);
    void mute_heard_again(bool muted), start_room_noises(bool again);
    bool issue_unit_order(std::int64_t handle, const OrderObj& order, int queue, bool lone = true);
    bool carry_out_order(std::int64_t handle, const OrderObj& order, int queue, bool lone);
    void set_script_controlled(std::int64_t handle, bool on);
    void script_hit(std::uint32_t attacker, std::uint32_t target);
    void scan_script_events(); void raise_casts_before_hits(const std::vector<sim::TapDamage>& damages);
    void scan_player_props();
    void note_unload(std::uint32_t id, int command);
    int unload_command(const sim::Unit& u, const sim::Order& o) const;
    void watch_transport(const sim::Unit& u, std::int64_t handle, UnitWatch& w, bool fire);
    void scan_unit_states(std::vector<sim::TapCast> casts);
    void scan_ability_stages(std::vector<sim::TapStage> taps, bool fire); void raise_morph_stages(std::vector<sim::TapStage>& taps, bool fire);
    std::size_t fire_idle(std::int64_t handle, bool idle);
    void fire_progress(const char* event, std::int64_t handle, std::int64_t other, int stage, const std::string& type);
    void fire_ability_event(std::int64_t handle, const std::string& abil, int cmd, int stage, std::int64_t target);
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
    std::vector<Skippable> skippable_around_;
    bool runs(const Skippable& s) const;
    std::size_t skips_ = 0;
    void scan_properties();
    void fire_selected(int script_player, std::int64_t handle, bool state);
    std::map<std::int64_t, bool> alliances_;
    std::map<std::int64_t, bool> player_states_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> custom_values_;
    std::map<std::pair<std::int64_t, std::string>, std::int64_t> table_instance_;
    double sound_seconds(std::int64_t soundlink);
    void note_sound_wait(std::int64_t played);
};

inline bool console_shown(const MissionScript& script, std::int64_t tick) {
    return tick >= script.screen_marks().scene.console_back && script.presentation().console_shown(tick);
}

}

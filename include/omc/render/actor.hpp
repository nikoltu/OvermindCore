#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/anim.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::data {
class Catalog;
}

namespace omc::render {

struct ActorRules;
struct AnimArgs;

struct AudioSink;

enum class AnimState {
    Birth, Stand, Walk, Attack, Death, Gather, Cast,
    FlyStart, FlyStand, FlyWalk, FlyEnd
};
inline constexpr int kAnimStateCount = 11;

struct AnimSlot {
    std::string name;
    std::vector<std::string> props;
    int sequence = -1;
    float time_ms = 0;
    bool looping = false;
    int priority = 0;
    std::string group;
    std::vector<std::string> closing;
    std::vector<std::string> content;
    bool closing_phase = false;
    bool content_once = false;
    bool content_playing = false;
    bool stop_pending = false;
    bool global = false;
    bool clip_once = false;
    bool release_on_close = false;
    float rate = 1.0f;
    float phase_rate = 1.0f;
    float blend_in_ms = -1.0f;
    float blend_out_ms = -1.0f;
    bool timed = false;
    std::uint32_t play = 0;
    bool looped = false;
    bool full_match = false;
    std::uint32_t take = 0;
};

struct ActorEventRule {
    std::string head, subject, sub;
    std::vector<std::pair<std::string, std::string>> filters;
    std::string verb;
    std::vector<std::string> args;
    std::string target;
};

struct ActorEvent {
    std::string head, subject, sub;
    std::vector<std::pair<std::string, std::string>> ctx;
};

struct ActorTimer {
    std::string name;
    float left_ms = 0;
};

struct LookAtDef {
    std::string id;
    std::vector<std::string> aliases;
    std::string group;
    float weight = 1.0f;
    float start_ms = 0.0f;
    float stop_ms = 0.0f;
};

struct LookAtState {
    LookAtDef def;
    bool engaged = false;
    float level = 0.0f;
};

std::vector<LookAtDef> lookat_defs_for(const data::Catalog& cat, const std::vector<ActorEventRule>& rules);

struct ActorInstance;
struct SiteRun;
struct ActorChild {
    std::string name;
    std::vector<ActorEventRule> rules;
    std::shared_ptr<ActorInstance> rig;
    std::vector<std::vector<std::string>> ladder;
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float yaw = 0.0f;
    int construction_stage = -1;
    bool finishing = false;
    float finish_len_ms = 0.0f;
    bool addition = false;
    bool sited = false;
    bool own_scale = false;
    bool ending = false;
    std::string site;
    std::shared_ptr<SiteRun> site_run;
    float offset[3] = {0.0f, 0.0f, 0.0f};
    std::vector<std::pair<std::string, std::vector<std::string>>> pending;
    float alive_ms = 0.0f;
    bool look_sent = false;
};

struct ActorInstance {
    const formats::Model* model = nullptr;
    const ActorRules* rules = nullptr;
    uint64_t seed = 0;
    float facing = 0.0f;
    bool facing_known = false;
    AnimState baseline = AnimState::Stand;
    AnimState oneshot = AnimState::Birth;
    bool has_oneshot = true;
    bool dead = false;
    float clock = 0;
    static constexpr float kDefaultBlendMs = 200.0f;
    float blend_time_ms = kDefaultBlendMs;
    bool blend_time_set = false;
    float bus_blend_ms = -1.0f;
    float latched_blend_ms = -1.0f;
    int prev_seq = -1;
    float prev_time_ms = 0;
    float blend_left_ms = 0, blend_total_ms = 0;
    std::uint32_t noted_play = 0;
    float noted_blend_out_ms = -1.0f;
    int noted_seq = -1;
    float noted_time_ms = 0.0f;
    bool noted_loops = false;
    bool prev_loops = false;
    ClipLayers noted_layers;
    ClipLayers prev_layers;
    int prev2_seq = -1;
    float prev2_time_ms = 0.0f;
    bool prev2_loops = false;
    float prev2_share = 0.0f;
    ClipLayers prev2_layers;
    bool turret_bound = false;
    bool reach_bound = false;
    int reach_tip = -1, reach_root = -1, reach_weapon = -1;
    bool reach_live = false;
    float reach_last_x = 0.0f, reach_last_y = 0.0f, retract_t0 = -1.0f, retract_from_x = 0.0f, retract_from_y = 0.0f, retract_dist = 0.0f;
    std::uint32_t reach_target_id = 0;
    bool reach_has_target = false;
    float retract_delay = 0.0f, retract_v0 = 0.0f, retract_acc = 0.0f, retract_vmax = 0.0f;
    float ret_lte[2] = {0.0f, 0.0f}, ret_v0[2] = {0.0f, 0.0f}, ret_acc[2] = {0.0f, 0.0f}, ret_vmax[2] = {0.0f, 0.0f};
    int ret_n = 0;
    int turret_bone = -1;
    float turret_yaw = 0.0f;
    float turret_goal = 0.0f;
    bool turret_has_goal = false;
    float turret_rate_rad = 0.0f, turret_arc_rad = 0.0f, turret_start_rad = 0.0f, turret_idle_rate_rad = 0.0f;
    bool turret_spin = false;
    bool turret_hold = false;
    bool turret_had_goal = false;
    float turret_fidget_min_s = 0.0f, turret_fidget_max_s = 0.0f, turret_fidget_turn_rad = 0.0f, turret_fidget_rate_rad = 0.0f;
    float turret_fidget_chance = 0.0f;
    float turret_fidget_wait_s = -1.0f;
    float turret_fidget_offset = 0.0f;
    bool turret_fidget_turning = false;
    std::uint32_t turret_fidget_rng = 0;
    std::vector<LookAtState> lookats;
    std::string lookat_for;
    std::uint32_t look_target_unit = 0xffffffffu;
    bool look_has_point = false;
    float look_point[3] = {0.0f, 0.0f, 0.0f};
    bool turret_target_set = false;
    void lookat_verb(const std::string& target, const std::string& verb);
    void advance_lookats(float dt_ms);
    void note_pose(int seq, float time_ms, const ClipLayers* layers = nullptr);
    void reset_blend();
    void advance_base(float dt_ms, bool collect);
    float blend_out() const {
        return (prev_seq >= 0 && blend_total_ms > 0.0f && blend_left_ms > 0.0f) ? blend_left_ms / blend_total_ms : 0.0f;
    }
    float blend_weight() const { return blend_out() * (prev2_seq >= 0 ? 1.0f - prev2_share : 1.0f); }
    float blend2_weight() const { return prev2_seq >= 0 ? blend_out() * prev2_share : 0.0f; }
    float walk_scale = 1.0f;
    uint32_t swing = 0;
    int cached_seq[kAnimStateCount] = {-2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2};
    uint32_t idle_loops = 0;
    uint32_t walk_loops = 0;
    uint32_t slot_plays = 0;
    uint32_t play_count = 0;
    uint32_t oneshot_plays = 0;
    std::vector<std::string> paused_names;
    bool paused_all = false;
    bool anim_paused(const std::string& slot) const;
    std::vector<std::string> anim_groups;
    std::vector<std::string> birth_clips;
    bool baseline_stopped = false;

    std::vector<formats::M3Event> last_events;
    bool clip_told = false;

    std::vector<AnimSlot> slots;

    std::vector<ActorEventRule> event_rules;
    uint32_t events_seen = 0;
    std::string model_link;
    std::string model_link_for;

    int model_variation = -1;

    void bind_event_rules(std::vector<ActorEventRule> rules);
    int apply_birth_groups(const std::string& unit_id);
    std::vector<ActorTimer> timers;
    std::vector<ActorEvent> queued;
    bool sending = false;
    std::size_t bus_overflow = 0;
    std::size_t unhandled_verbs = 0;
    std::map<std::string, std::size_t> dropped_verbs;
    std::vector<std::string> texture_picks;
    bool textures_seeded = false;
    std::string slot_wish;
    bool slot_chosen = false, slot_seeded = false;
    void drop_verb(const ActorEventRule& r);
    float bus_tint[3] = {1.0f, 1.0f, 1.0f};
    bool bus_tint_set = false;
    struct TintLayer {
        std::string key;
        float rgb[3] = {1.0f, 1.0f, 1.0f};
    };
    std::vector<TintLayer> tint_layers;
    float tint_from[3] = {1.0f, 1.0f, 1.0f};
    float tint_to[3] = {1.0f, 1.0f, 1.0f};
    float tint_blend_ms = 0.0f;
    float tint_left_ms = 0.0f;
    void retarget_tint(float blend_ms);
    void advance_tint(float dt_ms);
    bool host_owned = false;
    bool self_destroyed = false;
    void bracket_closed(const std::string& slot);
    void close_bracket_now(const std::string& slot);
    void settle_brackets();
    float bus_scale = 1.0f;
    bool bus_scale_set = false;
    std::string bus_model_swap;
    float bus_opacity = 1.0f;
    bool bus_opacity_set = false;
    std::map<std::string, float> anim_time_scales;
    float walk_anim_bus = 0.0f;
    bool bus_visible = true;
    bool bus_visible_set = false;
    float opacity_from = 1.0f, opacity_to = 1.0f, opacity_blend_ms = 0.0f, opacity_left_ms = 0.0f;
    void advance_opacity(float dt_ms);
    bool unit_body = false;
    bool look_touched = false;
    std::vector<std::pair<std::string, std::vector<std::string>>> look_sends;
    void forward_look(const std::string& verb, const std::vector<std::string>& args);
    bool hides_for_good(const ActorEventRule& r) const;
    int route_sends = 0;
    std::vector<ActorEventRule> outbox;
    std::vector<ActorEventRule> refs_sent;
    std::vector<ActorEventRule> sounds_sent;
    std::string last_made;
    bool keep_ref(const ActorEventRule& r);
    void send(const std::string& verb, const std::vector<std::string>& args);
    std::size_t unanswerable_filters = 0;
    std::map<std::string, int> status;
    void set_status(const std::string& name, int value, bool raise_set);
    std::size_t rules_fired = 0;

    void raise(const std::string& head, const std::string& subject = std::string(),
               const std::string& sub = std::string(),
               std::vector<std::pair<std::string, std::string>> ctx = {});
    void pump(float dt_ms);
    void expire_timers(float dt_ms);
    void send_to_child(const ActorEventRule& r);
    bool route_rule(const ActorEventRule& r, std::size_t& done);
    void start_slot(const ActorEventRule& r, const ActorEvent& ev,
                    std::set<std::string>& bracket_started);
    void stop_slot(const ActorEventRule& r);
    void end_clip(const std::string& slot);
    void destroy_children(const ActorEvent& ev);
    bool timer_armed(const std::string& name) const;

    std::vector<ActorChild> children;
    std::function<std::vector<ActorEventRule>(const std::string&)> child_rules;
    bool has_child(const std::string& name) const;
    std::string harvest_abil;

    int construction_stage = -1;
    float fit_next_ms = 0.0f;
    AnimState current() const { return has_oneshot ? oneshot : baseline; }
    void fit_slot_to_event(const std::string& slot, const ActorEvent& ev);
    void anim_play(const std::string& name, const std::vector<std::string>& props,
                   bool looping = true, int priority = 0, bool full_match = false);
    int clip_of(const std::vector<std::string>& props, bool full_match, std::uint32_t take) const;
    void late_clips();
    void regroup_loops(const std::vector<std::string>& before);
    void raise_model_events();
    void told(const std::string& verb);
    float first_step(float dt_ms);
    void report_missing_clip(const std::string& name);
    void time_slot(const std::string& name, const AnimArgs& how);
    void complete_slot(const std::string& name, float share);
    float play_blend_ms();
    void anim_clear(const std::string& name);
    void anim_clear_all_but(const std::string& name);
    void set_clear_blend(const std::vector<std::string>& args);
    bool anim_playing(const std::string& name) const;
    const AnimSlot* top_slot() const;
    AnimSlot* top_slot();
    int current_sequence();
    float current_time() const;
    float current_rate() const;
    bool looped() const;
    ClipLayers global_layers() const;
    const std::vector<std::string>& tokens_of(AnimState s) const;
    int sequence_of(AnimState s);
    void trigger(AnimState s);
    void set_air_activity(bool moving);
    void set_activity(bool moving, bool gathering);
    void advance(float dt_ms);
    Mat4 orient() const { return rotation_z(facing + 1.5707963f); }

    std::vector<Mat4> pose_now();
    bool attachment(const std::string& name, Mat4& out);
};

void trace_drops(const std::string& actor, const std::map<std::string, std::size_t>& dropped);

struct ActorDriver {
    std::function<std::vector<ActorEventRule>(const std::string&)> unit_rules;
    std::function<std::vector<ActorEventRule>(const std::string&)> sub_actor_rules;
    std::function<std::string(const std::string&)> harvest_ability;
    std::function<std::vector<LookAtDef>(const std::string&)> unit_lookats;
    std::function<std::uint32_t(std::uint32_t)> turret_lock_target;

    struct BurrowPair {
        std::string down_ability;
        std::string up_ability;
        std::string down_key;
        std::string up_key;
        std::string variant;
        double down_ms = 0;
        double up_ms = 0;
    };
    std::function<BurrowPair(const std::string&)> burrow_pair;
    std::function<BurrowPair(const std::string&)> depot_pair;
    std::function<std::string(uint32_t)> morph_target;
    std::function<int(int, const std::string&)> validate_player;
    const data::Catalog* catalog = nullptr;
    std::function<float(const sim::Unit&)> unit_height;
    std::function<std::string(const sim::Unit&, int)> cooldown_ability;
    struct FidgetSpec {
        double delay_min = 0, delay_max = 0, turn_angle = 0, turning_rate = 0;
        double w_anim = 0, w_idle = 0, w_turn = 0, w_move = 0;
    };
    std::map<std::string, FidgetSpec> fidget_specs;
    std::map<std::string, std::string> transport_abilities;
    std::map<int, std::size_t> upgrades_seen;

    struct Shadow {
        bool known = false;
        bool alive = true;
        sim::Fixed x, y, cooldown;
        std::uint32_t cast_count = 0;
        int build_charges = -2;
        bool flying = false;
        bool gathering = false;
        int res_level = -1;
        std::int32_t res_cap = 0;
        int res_depleted = -1;
        int power_down = -1;
        bool burrowed = false;
        float burrow_finish_ms = -1.0f;
        bool burrow_finish_down = false;
        bool burrow_sim_timed = false;
        bool lowered = false;
        float depot_finish_ms = -1.0f;
        bool depot_finish_down = false;
        bool depot_sim_timed = false;
        std::string catalog_id;
        std::string morph_to;
        std::string reborn_start;
        bool constructing = false;
        bool moving = false;
        bool created_raised = false;
        bool destroyed_raised = false;
        bool attacking = false;
        std::string last_weapon;
        float fidget_left_ms = -1.0f;
        std::uint32_t fidget_count = 0;
        bool turn_active = false;
        float turn_target = 0.0f;
        std::int32_t sim_facing_raw = 0;
        bool sim_facing_seen = false;
        bool sim_facing_follow = false;
        bool loaded = false;
        std::string cargo_ability;
        std::vector<std::string> cooldown_live;
        float dead_ms = 0.0f;
        float parked_ms = 0.0f;
    };
    std::vector<Shadow> shadows;
    std::vector<ActorInstance> actors;
    std::vector<const formats::Model*> models;
    std::vector<const ActorRules*> rules;
    const formats::Model* default_model = nullptr;
    const ActorRules* default_rules = nullptr;
    static const formats::Model* late_model();
    const formats::Model* model_of(std::uint32_t unit_id) const;
    AudioSink* audio = nullptr;

    void set_model(uint32_t unit_id, const formats::Model* m) {
        if (unit_id >= models.size()) models.resize(unit_id + 1, nullptr);
        models[unit_id] = m;
    }
    void set_rules(uint32_t unit_id, const ActorRules* r) {
        if (unit_id >= rules.size()) rules.resize(unit_id + 1, nullptr);
        rules[unit_id] = r;
    }
    void set_spawn_facing(uint32_t unit_id, float yaw) {
        if (unit_id >= spawn_facing.size()) {
            spawn_facing.resize(unit_id + 1, 0.0f);
            spawn_facing_set.resize(unit_id + 1, 0);
        }
        spawn_facing[unit_id] = yaw;
        spawn_facing_set[unit_id] = 1;
    }
    std::vector<float> spawn_facing;
    std::vector<char> spawn_facing_set;
    void set_placed(uint32_t unit_id) {
        if (unit_id >= placed.size()) placed.resize(unit_id + 1, 0);
        placed[unit_id] = 1;
    }
    std::vector<char> placed;
    void observe(const sim::World& world, float dt_ms, bool sim_ticked = true);
    void observe_upgrades(const sim::World& world);
    void finish_burrow(const sim::Unit& u, Shadow& s, ActorInstance& a);
    void first_sight(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a);
    void burrow_edge(const sim::Unit& u, Shadow& s, ActorInstance& a);
    void depot_edge(const sim::Unit& u, Shadow& s, ActorInstance& a, float dt_ms);
    void resource_edges(const sim::Unit& u, Shadow& s, ActorInstance& a);
    void look_targets(const sim::World& world, const sim::Unit& u, ActorInstance& a);
    void weapon_start(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a);
    void morph_edges(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a);
    void heading(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a);
    void fidget(const sim::Unit& u, Shadow& s, ActorInstance& a, float dt_ms);
    void cargo_edge(const sim::World& world, const sim::Unit& u, Shadow& s, ActorInstance& a, bool sim_ticked);
    void cooldown_edges(const sim::Unit& u, Shadow& s, ActorInstance& a, bool sim_ticked);
    std::map<std::string, std::map<std::string, std::size_t>> dropped_by_unit(const sim::World& world) const;
};

}

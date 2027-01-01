#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/actor.hpp"
#include "omc/render/site_rig.hpp"

namespace omc::sim {
class World;
}

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct EffectActor {
    std::string actor;
    std::string family;
    std::string head, subject;
    std::string site;
    std::uint64_t instance = 0;
    std::string site_op;
    mutable render::SiteRun site_run;
    std::uint32_t unit = sim::kNoTarget;
    bool stationary = false;
    bool from_field = false;
    bool dying = false;
    float x = 0.0f, y = 0.0f;
    float tx = 0.0f, ty = 0.0f;
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float base_scale[3] = {1.0f, 1.0f, 1.0f};
    int player = -1;
    std::string cmodel;
    const formats::Model* model = nullptr;
    render::ActorInstance inst;
    int seq = -1;
    float time_ms = 0.0f;
    float age_ms = 0.0f;
    float orphan_ms = -1.0f;
    float end_ms = -1.0f;
    std::uint64_t fade_id = 0;
    std::uint64_t field_key = 0;
    float field_on_s = -1.0f;
    std::string field_on_behavior;
    std::string death_model;
    std::uint32_t caster = sim::kNoTarget, target = sim::kNoTarget;
    std::vector<render::ActorEventRule> damage_rules;
    float auto_scale = 0.0f;
    float auto_ref = 0.5f;
    float anim_speed = 1.0f;
    bool inherit_scale = false;
    bool held = false;
    bool script = false;
    std::uint64_t script_key = 0;
    std::uint64_t serial = 0;
    float z = 0.0f;
    float yaw = 0.0f;
    bool yaw_set = false;
    bool beam() const { return family == "CActorBeamSimple"; }
    bool overlay() const { return family == "CActorModelMaterial" || family == "CActorSimple"; }
    bool closing() const {
        for (const render::AnimSlot& s : inst.slots)
            if (s.closing_phase) return true;
        return false;
    }
    struct ModelEvt {
        std::string anim, name;
        float time_ms = 0.0f;
    };
    std::vector<ModelEvt> model_evts;
};

float projector_fade_ms(const formats::Model* model);

struct UnitGlaze {
    std::string cmodel;
    std::string owner;
    const formats::Model* model = nullptr;
    int seq = -1;
    float time_ms = 0.0f;
};

struct ActionReaction {
    std::string actor;
    std::string surface;
    std::string cmodel;
    std::string sound;
    std::uint32_t unit = sim::kNoTarget;
    float x = 0.0f, y = 0.0f;
};

struct UnitLook {
    render::ActorInstance bus;
    std::vector<UnitGlaze> glazes;
};

class EffectActorHost {
public:
    static constexpr float kOrphanMs = 10000.0f;
    static constexpr std::size_t kMostFading = 256;
    using ModelLookup = std::function<const formats::Model*(const std::string& cmodel_id)>;
    using SoundCue = std::function<void(const std::string& sound_id)>;
    using UnitSend = std::function<void(std::uint32_t unit, const std::string& verb, const std::vector<std::string>& args)>;

    void bind(const data::Catalog* cat, ModelLookup models, SoundCue sound = {});
    void set_unit_send(UnitSend send) { unit_send_ = std::move(send); }
    bool bound() const { return cat_ != nullptr; }
    void take_unit_looks(const sim::World& w, std::vector<render::ActorInstance>& units);
    bool ref_send(const std::string& name, std::uint32_t unit, const std::string& message);
    using DropTable = std::map<std::string, std::map<std::string, std::size_t>>;
    DropTable dropped(const sim::World& w) const;
    void observe(const sim::World& w, float dt_ms, bool ticked = true);
    void clear_loose();
    const UnitLook* look(std::uint32_t unit) const {
        if (looks_.empty()) return nullptr;
        auto it = looks_.find(unit);
        return it == looks_.end() ? nullptr : &it->second;
    }

    const std::vector<EffectActor>& actors() const { return actors_; }
    const std::vector<EffectActor>& fading() const { return fading_; }
    std::size_t count(const std::string& actor) const;
    const EffectActor* find(const std::string& actor) const;
    const std::vector<std::string>& sounds() const { return sounds_; }
    std::size_t created_total() const { return created_total_; }
    std::size_t destroyed_total() const { return destroyed_total_; }
    std::size_t skipped_filters() const { return skipped_filters_; }
    std::size_t skipped_families() const { return skipped_families_; }
    std::size_t action_damages() const { return action_damages_; }
    std::vector<std::pair<std::uint32_t, render::ActorEventRule>> sounds_sent;
    std::vector<ActionReaction> take_reactions() { return std::move(reactions_); }
    std::uint64_t script_model_create(const std::string& cmodel);
    bool script_model_send(std::uint64_t key, const std::string& message);
    bool script_model_destroy(std::uint64_t key);
    std::size_t script_model_count() const;
    std::vector<render::ActorEventRule> actor_rules(const std::string& actor, const std::string& family) const { return rules_of(actor, family); }

private:
    struct Edge {
        std::string head, subject, sub;
        std::uint64_t instance = 0;
        std::uint32_t caster = sim::kNoTarget, target = sim::kNoTarget;
        float src_x = 0, src_y = 0, tx = 0, ty = 0;
        int player = -1;
        std::uint32_t on_unit = sim::kNoTarget;
    };
    void edge(const sim::World& w, const Edge& e);
    void create(const sim::World& w, const Edge& e, const std::string& actor, const std::string& family,
                const std::string& site);
    void create_field_actor(const sim::World& w, const sim::ForceFieldInstance& ff, std::uint64_t key);
    bool resolve_model(EffectActor& a, const std::string& cmodel_override);
    void field_life_rules(EffectActor& a, const std::string& unit);
    const std::string& jump_behavior(const std::string& unit);
    void watch_jumps(const sim::World& w);
    std::vector<render::ActorEventRule> rules_of(const std::string& actor, const std::string& family) const;
    void cue_sound_actor(const std::string& actor);
    struct RefTarget {
        std::uint64_t serial = 0;
        std::uint32_t unit = sim::kNoTarget;
    };
    std::map<std::string, RefTarget> refs_;
    void take_refs(std::vector<render::ActorEventRule>& sent, std::uint64_t serial, std::uint32_t unit);
    bool tell(EffectActor& a, const std::vector<std::string>& words);
    const std::string& name_of(std::unordered_map<std::uint32_t, std::string>& map, const char* family,
                               std::uint32_t tag) const;
    void model_events(EffectActor& a, int seq_before, float t_before);
    void raise_on_unit(const sim::World& w, const Edge& e, std::uint32_t unit, const char* at);
    void deliver(const sim::World& w, const Edge& e, std::uint32_t unit, const std::string& from_actor,
                 const std::string& from_cmodel, std::vector<render::ActorEventRule> sends);
    const std::vector<render::ActorEventRule>& unit_rules(const std::string& catalog_id);
    std::string family_of(const std::string& actor) const;
    std::shared_ptr<const data::SiteOps> site_ops_of(const std::string& family, const std::string& actor);
    const std::string& channel_abil(const std::string& effect);
    void sync_glazes();
    void action_damage(const sim::World& w, const Edge& e, const EffectActor& a);

    bool visuals_ = true;
    bool field_life_ = true;
    bool jump_look_ = true;
    struct BodyLife {
        std::uint32_t unit = sim::kNoTarget;
        float on_s = -1.0f;
        std::string behavior;
    };
    std::map<std::uint64_t, BodyLife> body_life_;
    std::unordered_map<std::uint32_t, int> jumps_;
    std::unordered_map<std::string, std::string> jump_behaviors_;
    std::vector<float> last_xy_;
    std::vector<std::uint8_t> birth_seen_;
    bool birth_primed_ = false;
    UnitSend unit_send_;
    int signal_depth_ = 0;
    std::unordered_map<std::uint32_t, UnitLook> looks_;
    std::unordered_map<std::string, std::vector<render::ActorEventRule>> unit_rules_;
    std::unordered_map<std::string, std::string> channel_abils_;
    std::unordered_map<std::string, std::shared_ptr<const data::SiteOps>> site_ops_;
    bool channel_built_ = false;
    const data::Catalog* cat_ = nullptr;
    ModelLookup models_;
    SoundCue sound_;
    std::vector<EffectActor> actors_;
    std::vector<EffectActor> fading_;
    std::uint64_t next_fade_ = 0;
    void step_fading(const sim::World& w, float dt_ms);
    void play_presentation(const sim::World& w);
    void watch_births(const sim::World& w);
    void watch_behaviors(const sim::World& w);
    void field_actors_on(std::uint64_t k, float elapsed);
    void field_body_on(const sim::World& w, const sim::ForceFieldInstance& ff, std::uint64_t k, float elapsed);
    void watch_fields(const sim::World& w);
    void advance_actor(const sim::World& w, EffectActor& a, float dt_ms);
    void send_messages(const sim::World& w, std::size_t i);
    static bool age_actor(EffectActor& a, float dt_ms);
    void retire_actor(const sim::World& w, EffectActor& a);
    void step_actors(const sim::World& w, float dt_ms);
    void step_looks(const sim::World& w, float dt_ms);
    std::uint64_t last_seq_ = 0;

public:
    void start_over(const sim::World& w);

private:
    std::map<std::uint32_t, std::set<std::uint32_t>> held_;
    std::map<std::uint64_t, bool> fields_;
    mutable std::unordered_map<std::uint32_t, std::string> effect_names_, behavior_names_, unit_names_, abil_names_;
    mutable std::unordered_map<std::string, std::string> unit_actor_;
    std::vector<std::string> sounds_;
    std::size_t created_total_ = 0, destroyed_total_ = 0, skipped_filters_ = 0, skipped_families_ = 0;
    std::size_t action_damages_ = 0;
    std::vector<ActionReaction> reactions_;
    bool action_actors_ = true;
    void note_dropped(const std::string& actor, const std::map<std::string, std::size_t>& verbs);
    DropTable dropped_;
    std::uint64_t script_next_ = 1;
    bool validate_unit_ = true;
};

}

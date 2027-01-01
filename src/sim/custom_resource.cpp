#include "omc/sim/custom_resource.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/sim/script_access.hpp"

namespace omc::sim {

bool harvest_cancel_old() {
    static const bool v = std::getenv("OMC_HARVEST_CANCEL_OLD") != nullptr;
    return v;
}

bool harvest_stages_old() {
    static const bool kOld = std::getenv("OMC_HARVEST_STAGES_OLD") != nullptr;
    return kOld;
}

bool morph_stages_old() {
    static const bool old = std::getenv("OMC_SCRIPT_MORPH_STAGE_OLD") != nullptr;
    return old;
}

void ScriptAccess::tap_stage(World& world, const TapStage& s) {
    EventLog& log = world.events_;
    if (log.event_tap && !harvest_stages_old() && log.tap_stages.size() < 4096) log.tap_stages.push_back(s);
}

void ScriptAccess::tap_morph(World& world, const Unit& u, std::int32_t stage) {
    EventLog& log = world.events_;
    if (!log.event_tap || log.tap_stages.size() >= 4096 || u.morph_proto < 0) return;
    const Unit* first = world.morph_origin(u.id);
    log.tap_stages.push_back({u.id, kNoAbility, kNoTarget, kMorphCommand, stage, first ? first->catalog_id : u.catalog_id,
                              world.spawn_protos_[std::size_t(u.morph_proto)].catalog_id});
}

std::size_t ScriptAccess::forms_begun(const World& world, std::uint32_t unit) {
    const std::vector<TapStage>& taps = world.events_.tap_stages;
    return std::size_t(std::count_if(taps.begin(), taps.end(), [unit](const TapStage& t) {
        return t.id == unit && t.command == kMorphCommand && t.stage == kStageMorphStart;
    }));
}

void ScriptAccess::tap_burrow_end(World& world, std::uint32_t unit) {
    EventLog& log = world.events_;
    if (log.event_tap && log.tap_stages.size() < 4096) log.tap_stages.push_back({unit, kNoAbility, kNoTarget, kMorphCommand, kStageMorphEnd, {}, {}, {}});
}

void ScriptAccess::name_form(World& world, std::uint32_t unit, const std::string& ability) {
    EventLog& log = world.events_;
    if (!log.event_tap || ability.empty()) return;
    if (world.is_morphing(unit)) {
        const auto last = std::find_if(log.tap_stages.rbegin(), log.tap_stages.rend(), [unit](const TapStage& t) {
            return t.id == unit && t.command == kMorphCommand && t.stage == kStageMorphStart;
        });
        if (last != log.tap_stages.rend()) last->name = ability;
        return;
    }
    if (log.tap_stages.size() >= 4096) return;
    log.tap_stages.push_back({unit, kNoAbility, kNoTarget, kMorphCommand, kStageMorphStart, {}, {}, ability});
    if (!world.is_burrowing(unit)) tap_burrow_end(world, unit);
}

std::vector<TapStage> ScriptAccess::take_stages(World& world) { return EventLog::take(world.events_.tap_stages); }
void ScriptAccess::set_shot_tap(World& world, bool on) { world.events_.shot_tap = on; }
std::vector<TapShot> ScriptAccess::take_shots(World& world) { return EventLog::take(world.events_.tap_shots); }

void ScriptAccess::set_carry_behaviors(World& world, std::map<std::uint32_t, EffectRef> m) { world.effect_state_.carry_behaviors = std::move(m); }

void ScriptAccess::take_custom_load(World& world, Unit& u, const Unit& node) {
    u.carry_kind = node.resource_kind;
    const std::uint32_t tag = node.resource_buff;
    if (tag == 0) return;
    const auto it = world.effect_state_.carry_behaviors.find(tag);
    if (it != world.effect_state_.carry_behaviors.end()) {
        world.add_script_behavior(u.id, it->second);
        return;
    }
    BehaviorInstance b;
    b.kind = kCastBehaviorKind;
    b.src = tag;
    b.permanent = true;
    b.caster = u.id;
    world.add_behavior(u.id, b);
}

void ScriptAccess::drop_custom_load(World& world, Unit& u) {
    u.carry_kind = 0;
    const std::uint32_t tag = u.carry_source < world.units_.size() ? world.units_[u.carry_source].resource_buff : 0;
    if (tag == 0) return;
    const auto it = world.effect_state_.carry_behaviors.find(tag);
    if (it != world.effect_state_.carry_behaviors.end()) world.remove_script_behavior(u.id, it->second);
    else world.remove_linked_behavior(u.id, tag, 0);
}

}

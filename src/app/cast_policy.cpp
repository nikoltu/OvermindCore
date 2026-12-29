#include "omc/app/cast_policy.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

bool CastPolicy::ability_flag(const std::string& abil_id, const std::string& flag) const {
    const std::string key = abil_id + '\x1f' + flag;
    if (auto it = flag_cache_.find(key); it != flag_cache_.end()) return it->second;
    int own = -1;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& n : nodes)
            if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == flag)
                own = n.attr_or("value", "") == "1";
    };
    scan(cat_->resolved("CAbil", abil_id));
    if (own < 0)
        if (const data::Catalog::Entry* e = cat_->find("CAbil", abil_id)) {
            if (const std::vector<core::XmlNode>* d = cat_->tag_default_indexed_nodes(e->tag)) scan(*d);
            if (own < 0 && e->tag.rfind("CAbilEffect", 0) == 0)
                if (const std::vector<core::XmlNode>* d = cat_->tag_default_indexed_nodes("CAbilEffect")) scan(*d);
        }
    return flag_cache_[key] = own == 1;
}

bool CastPolicy::register_offensive(sim::World& world, const std::string& unit_id,
                                    const std::string& abil_id) {
    auto b = make_ability_ai(*cat_, abil_id);
    if (!b) return false;
    if (const auto* e = cat_->find("CAbil", abil_id); e && e->tag == "CAbilEffectInstant")
        return false;
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < int32_t(b->tree.size());
    const sim::EffectNode* rn = has_tree ? &b->tree[b->tree_root] : nullptr;
    const sim::EffectKind eff_kind = rn ? rn->kind : b->def.kind;
    if (rn && rn->kind == sim::EffectKind::EnumArea && !(rn->search_affiliation & sim::kAffilEnemy))
        return false;
    if (eff_kind == sim::EffectKind::CreateUnit || eff_kind == sim::EffectKind::Morph) return false;
    if (eff_kind == sim::EffectKind::Reveal) return false;
    if (eff_kind == sim::EffectKind::Force) return false;
    if (eff_kind == sim::EffectKind::PhaseShift) return false;
    if (eff_kind == sim::EffectKind::Inject) return false;
    if (eff_kind == sim::EffectKind::RemoveBehavior) return false;
    if (eff_kind == sim::EffectKind::ApplyBehavior) {
        const bool root_ = rn ? rn->beh_root : b->def.beh_root;
        const bool stun_ = rn ? rn->beh_stun : b->def.beh_stun;
        const bool ctrl_ = rn ? rn->beh_control_transfer : b->def.beh_control_transfer;
        const sim::Fixed dot_ = rn ? rn->beh_dmg_per_tick : b->def.beh_dmg_per_tick;
        const sim::Fixed msm_ = rn ? rn->move_speed_mult : b->def.move_speed_mult;
        const sim::Fixed asm_ = rn ? rn->attack_speed_mult : b->def.attack_speed_mult;
        const auto kOne = sim::Fixed::from_int(1).raw();
        if (!ctrl_ && !root_ && !stun_ && dot_.raw() == 0 && msm_.raw() == kOne && asm_.raw() == kOne)
            return false;
    }
    Entry e = book_entry(world, unit_id, *b);
    e.point_cast = (eff_kind == sim::EffectKind::CreatePersistent ||
                    eff_kind == sim::EffectKind::EnumArea);
    if (e.point_cast) e.aoe_radius = rn ? rn->radius : b->def.radius;
    if (rn && rn->kind == sim::EffectKind::UseCalldown && std::getenv("OMC_AI_CAST_UNARMED_CALLDOWN") == nullptr) {
        e.calldown_unit = rn->calldown_unit;
        e.calldown_count = rn->calldown_count;
    }
    entries_.push_back(std::move(e));
    return true;
}

bool CastPolicy::register_selfcast(sim::World& world, const std::string& unit_id, const std::string& abil_id,
                                   Fixed engage_range) {
    auto b = make_ability_ai(*cat_, abil_id);
    if (!b) return false;
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < int32_t(b->tree.size());
    const sim::EffectKind eff_kind =
        has_tree ? b->tree[b->tree_root].kind : b->def.kind;
    if (eff_kind != sim::EffectKind::ApplyBehavior) return false;
    Entry e = book_entry(world, unit_id, *b);
    e.self_cast = true;
    static const bool kSelfReqOld = std::getenv("OMC_SELFCAST_REQ_OLD") != nullptr;
    if (!kSelfReqOld) e.button_req = cat_->button_requirement(abil_id, "Execute");
    e.engage_range = engage_range;
    entries_.push_back(std::move(e));
    return true;
}

bool CastPolicy::toggle_autocast(sim::World& world, std::uint32_t unit, const std::string& abil_id) {
    if (unit >= world.units().size()) return false;
    const sim::Unit& u = world.units()[unit];
    bool cur = autocast_on(unit, abil_id, cat_->ability_autocast(abil_id).on_by_default);
    for (const Entry& e : autocast_entries(world, autocast_key(u)))
        if (e.abil_id == abil_id) { cur = autocast_on(unit, e.abil_id, e.autocast_default_on); break; }
    autocast_toggle_[toggle_key(unit, abil_id)] = !cur;
    return !cur;
}

bool CastPolicy::autocast_state(sim::World& world, std::uint32_t unit, const std::string& abil_id) {
    if (unit >= world.units().size()) return false;
    const sim::Unit& u = world.units()[unit];
    for (const Entry& e : autocast_entries(world, autocast_key(u)))
        if (e.abil_id == abil_id) return autocast_on(unit, e.abil_id, e.autocast_default_on);
    return autocast_on(unit, abil_id, cat_->ability_autocast(abil_id).on_by_default);
}

bool CastPolicy::autocast_peek(const sim::World& world, std::uint32_t unit, const std::string& abil_id) const {
    if (unit >= world.units().size()) return false;
    const auto it = autocast_cache_.find(autocast_key(world.units()[unit]));
    if (it != autocast_cache_.end())
        for (const Entry& e : it->second)
            if (e.abil_id == abil_id) return autocast_on(unit, e.abil_id, e.autocast_default_on);
    return autocast_on(unit, abil_id, cat_->ability_autocast(abil_id).on_by_default);
}

const std::vector<CastPolicy::Entry>& CastPolicy::autocast_entries(sim::World& world, const std::string& unit_id) {
    auto it = autocast_cache_.find(unit_id);
    if (it != autocast_cache_.end()) return it->second;
    std::vector<Entry> out;
    std::vector<std::string> abils;
    for (const data::AbilityCardButton& btn : cat_->unit_ability_card_buttons(unit_id)) abils.push_back(btn.ability);
    static const bool kCardOnlyOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
    if (!kCardOnlyOld)
        for (const std::string& a : cat_->array_links("CUnit", unit_id, "AbilArray"))
            if (std::find(abils.begin(), abils.end(), a) == abils.end()) abils.push_back(a);
    static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    for (const std::string& abil : abils) {
        const auto ac = cat_->ability_autocast(abil);
        if (!ac.offered || ac.range <= 0.0) continue;
        auto b = make_ability(*cat_, abil);
        note_reduced(abil, b);
        if (!b) continue;
        Entry e = book_entry(world, unit_id, *b);
        effect_abil_[abils_.effect_of(e.slot)] = abil;
        if (!kLockOnOld) {
            compile_autocast_validators(*cat_, abil, e.autocast_ops, e.autocast_roots);
            e.button_req = cat_->button_requirement(abil, "Execute");
        }
        e.autocast_filter = parse_autocast_filter(*cat_, abil);
        if (OMC_ENV_ONCE("OMC_AUTOCAST_VISIBLE_OLD")) e.autocast_filter.visible = false;
        if (OMC_ENV_ONCE("OMC_AUTOCAST_ALLY_OLD")) {
            const bool vis = e.autocast_filter.visible;
            e.autocast_filter = AutoCastFilter{};
            e.autocast_filter.visible = vis;
        }
        e.support = ac.targets_allies;
        e.engage_range = Fixed::from_double(ac.range);
        e.range = e.engage_range;
        e.abil_id = abil;
        if (const data::Catalog::Entry* ae = cat_->find("CAbil", abil); !kCardOnlyOld && ae && ae->tag == "CAbilEffectInstant")
            e.instant_self = true;
        e.autocast_default_on = ac.on_by_default;
        e.autocast_caster_gates = b->autocast_caster_gates;
        e.autocast_not_behaviors = b->autocast_not_behaviors;
        out.push_back(std::move(e));
    }
    const bool booked = !out.empty();
    const std::vector<Entry>& kept = autocast_cache_.emplace(unit_id, std::move(out)).first->second;
    if (booked && book_listener_) book_listener_(unit_id, std::string());
    return kept;
}

const CastPolicy::Entry* CastPolicy::book_ability(sim::World& world, const std::string& unit_id, const std::string& abil_id) {
    if (unit_id.empty() || abil_id.empty()) return nullptr;
    const std::string key = unit_id + '\x1f' + abil_id;
    auto it = ondemand_.find(key);
    if (it != ondemand_.end()) return &it->second;
    static const bool kRedirectBookOld = std::getenv("OMC_ABIL_TARGET_MODE_OLD") != nullptr;
    if (const data::Catalog::Entry* re = cat_->find("CAbil", abil_id);
        !kRedirectBookOld && re && re->tag == "CAbilRedirectInstant") {
        const std::string handed = cat_->scalar("CAbil", abil_id, "Abil").value_or("");
        if (!handed.empty() && cat_->find("CAbil", handed)) book_ability(world, unit_id, handed);
    }
    auto b = make_ability(*cat_, abil_id);
    note_reduced(abil_id, b);
    if (!b) return nullptr;
    if ((b->def.kind == sim::EffectKind::CreateUnit || b->def.kind == sim::EffectKind::PhaseShift) &&
        !b->spawn_unit.empty() && b->def.spawn_proto < 0) {
        sim::Unit proto = make_unit(*cat_, b->spawn_unit, 0);
        if (b->spawn_life.raw() > 0) proto.time_life = b->spawn_life;
        if (b->spawn_dmg_fraction.raw() != sim::Fixed::from_int(1).raw())
            proto.dmg_fraction = b->spawn_dmg_fraction;
        proto.deals_no_damage = b->spawn_no_damage;
        static const bool kSpawnBehOld = std::getenv("OMC_HALLUC_LOOK_OLD") != nullptr;
        if (!kSpawnBehOld)
            for (const std::string& beh : b->spawn_behaviors) {
                sim::BehaviorInstance bi;
                bi.present_src = behavior_id_hash(beh);
                bi.permanent = true;
                proto.behaviors.push_back(bi);
            }
        if (b->def.spawn_snap_resource) {
            const sim::MuleSystem::MuleStats st;
            const data::HarvestSpec hs = cat_->harvest_spec(b->spawn_unit);
            proto.carry_amount = hs.amount_request > 0 ? hs.amount_request : st.carry_amount;
            proto.carry_override = true;
            proto.saturation_exempt = true;
            proto.mine_time_mult =
                hs.time_mult > 0 ? sim::Fixed::from_double(hs.time_mult) : st.mine_time_mult;
            proto.return_delay = st.return_delay;
        }
        b->def.spawn_proto = world.add_spawn_proto(std::move(proto));
    }
    for (const auto& sp : b->tree_spawns)
        if (sp.first >= 0 && sp.first < int32_t(b->tree.size()) && b->tree[std::size_t(sp.first)].spawn_proto < 0)
            b->tree[std::size_t(sp.first)].spawn_proto = world.add_spawn_proto(make_unit(*cat_, sp.second, 0));
    if (!b->tree_salvage.empty()) {
        const data::UnitCost uc = data::unit_cost(*cat_, unit_id);
        for (int32_t k : b->tree_salvage)
            if (k >= 0 && k < int32_t(b->tree.size())) {
                b->tree[std::size_t(k)].mineral_cost = uc.minerals;
                b->tree[std::size_t(k)].gas_cost = uc.gas;
            }
    }
    Entry e = book_entry(world, unit_id, *b);
    effect_abil_[abils_.effect_of(e.slot)] = abil_id;
    static const bool kButtonOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (!kButtonOld) e.button_req = cat_->button_requirement(abil_id, "Execute");
    e.requires_creep = b->spawn_requires_creep;
    e.requires_spawner = b->requires_spawner_target;
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < int32_t(b->tree.size());
    const sim::EffectKind kind = has_tree ? b->tree[b->tree_root].kind : b->def.kind;
    e.support = (kind == sim::EffectKind::Heal || kind == sim::EffectKind::CreateHealer ||
                 kind == sim::EffectKind::Inject);
    if (b->from_effect_tree && b->target_rel_authored) {
        e.rel_authored = true;
        e.exc_rel = b->target_exc_rel;
    } else {
        static const bool kRelOld = std::getenv("OMC_CAST_FILTER_REL_OLD") != nullptr;
        bool authored = false;
        const bool harmful = kind == sim::EffectKind::Damage;
        const std::uint8_t m = (kRelOld || harmful) ? 0 : ability_target_excluded_rel(*cat_, abil_id, authored);
        if (authored) {
            e.rel_authored = true;
            e.exc_rel = m;
        }
    }
    const Entry* kept = &(ondemand_[key] = std::move(e));
    if (book_listener_) book_listener_(unit_id, abil_id);
    return kept;
}

}

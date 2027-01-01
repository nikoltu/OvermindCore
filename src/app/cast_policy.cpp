#include "omc/app/cast_policy.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/rules/train_row.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"
#include "match/match_internal.hpp"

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

void CastPolicy::print_gaps(const std::string& abil, bool built) {
    const AbilityGaps gaps = ability_gaps(*cat_, abil);
    if (!gaps.unbuilt.empty()) {
        reduced_.insert(abil);
        std::fprintf(stderr, "ability %s %s; unbuilt parts of its effect chain:", abil.c_str(),
                     built ? "runs on the reduced flat build" : "has no build and cannot be cast");
        for (const std::string& g : gaps.unbuilt) std::fprintf(stderr, " [%s]", g.c_str());
        std::fputc('\n', stderr);
    }
    static const bool kOld = std::getenv("OMC_ROOT_GAP_REPORT_OLD") != nullptr;
    if (kOld) return;
    for (const std::string& v : gaps.validators)
        if (printed_.insert("v " + v).second) std::fprintf(stderr, "validator %s does not compile, first met in ability %s\n", v.c_str(), abil.c_str());
    for (const std::string& t : gaps.tolerated)
        if (printed_.insert("t " + t).second) std::fprintf(stderr, "left out without a gap: %s, first met in ability %s\n", t.c_str(), abil.c_str());
}

void CastPolicy::list_gaps() {
    for (const std::string& abil : cat_->ids("CAbil")) {
        if (cat_->cabil_effect_link(abil).empty() || !looked_.insert(abil).second) continue;
        print_gaps(abil, make_ability(*cat_, abil).has_value());
    }
}

CastPolicy::ChargeNeed CastPolicy::charge_need(const sim::World& world, std::uint32_t caster_id,
                                               const std::string& abil_id) const {
    if (charge_kinds_ != world.unit_charge_kinds()) {
        charge_shapes_.clear();
        charge_kinds_ = world.unit_charge_kinds();
    }
    const AbilityUpgrades::Written* own = caster_id < world.units().size() ? upgrades_.written(*cat_, world, world.units()[caster_id].player, abil_id) : nullptr;
    const std::string key = own ? abil_id + '\x1f' + own->writes : abil_id;
    auto at = charge_shapes_.find(key);
    if (at == charge_shapes_.end()) at = charge_shapes_.emplace(key, read_charge(world, abil_id, own ? *own->catalog : *cat_)).first;
    ChargeNeed need = at->second.need;
    if (at->second.per_unit) need.spec.link += "#" + std::to_string(caster_id);
    return need;
}

CastPolicy::ChargeShape CastPolicy::read_charge(const sim::World& world, const std::string& abil_id, const data::Catalog& cat) const {
    static const bool no_pool = [] { const char* v = std::getenv("OMC_NO_CHARGE_POOL"); return v && v[0] == '1'; }();
    ChargeShape out;
    ChargeNeed& need = out.need;
    if (no_pool) return out;
    const data::ChargeSpec ch = data::ability_cost_charge(cat, abil_id);
    const sim::UnitCharge* own = world.unit_charge(behavior_id_hash(abil_id));
    if (!ch.found || ch.count_max <= 0.0 || (ch.location != "Player" && !own)) return out;
    need.use = std::max<int32_t>(1, int32_t(ch.count_use));
    need.spec.link = own ? own->spec.link : ch.link.empty() ? abil_id : ch.link;
    need.spec.max = int32_t(ch.count_max);
    need.spec.start = int32_t(ch.cast_start());
    need.spec.start_ticks = row_ticks(ch.time_start);
    need.spec.use_ticks = row_ticks(ch.time_use);
    out.per_unit = own && own->per_unit;
    return out;
}

bool CastPolicy::charges_ready(const sim::World& world, std::int32_t player, const ChargeNeed& need) {
    const sim::CastChargeSpec& c = need.spec;
    return need.use <= 0 || world.charge_pool_count(player, c.link, c.start, c.max, c.start_ticks, c.use_ticks) >= need.use;
}

void CastPolicy::add_charge(sim::World& world, const ChargeNeed& need, sim::CastCost& pay) {
    if (need.use <= 0) return;
    const sim::CastChargeSpec& c = need.spec;
    pay.charge = world.cast_charge_spec(c.link, c.start, c.max, c.start_ticks, c.use_ticks);
    pay.charge_use = need.use;
}

void CastPolicy::take_charge(sim::World& world, std::int32_t player, const ChargeNeed& need) {
    const sim::CastChargeSpec& c = need.spec;
    if (need.use > 0) world.charge_pool_take(player, c.link, c.start, c.max, c.start_ticks, c.use_ticks, need.use);
}

bool CastPolicy::autocast_charged(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const {
    return charges_ready(world, world.units()[caster_id].player, charge_need(world, caster_id, abil_id));
}

CastPolicy::Entry CastPolicy::computer_entry(sim::World& world, const std::string& unit_id, const std::string& abil_id,
                                             const AbilityBuild& shape) {
    static const bool kOld = std::getenv("OMC_AI_ABILITY_TREE_OLD") != nullptr;
    const Entry* own = kOld ? nullptr : book_ability(world, unit_id, abil_id);
    if (!own) return book_entry(world, unit_id, shape);
    Entry e;
    e.unit_id = unit_id;
    e.slot = own->slot;
    e.range = own->range;
    e.nearest = own->nearest;
    e.req_attr = own->req_attr;
    e.exc_attr = own->exc_attr;
    e.req_energy = own->req_energy;
    e.cooldown = own->cooldown;
    e.abil_id = abil_id;
    e.requires_ground = own->requires_ground;
    e.requires_air = own->requires_air;
    e.rel_authored = own->rel_authored;
    e.exc_rel = own->exc_rel;
    e.target_filter = own->target_filter;
    e.target_filter.visible = true;
    e.charged = data::ability_cost_charge(*cat_, abil_id).found;
    if (!shape.tree.empty() && shape.tree_root >= 0 && shape.tree_root < int32_t(shape.tree.size()))
        e.heal_vital = shape.tree[std::size_t(shape.tree_root)].heal_vital;
    return e;
}

bool CastPolicy::computer_cast(sim::World& world, std::uint32_t caster, const Entry& e, std::uint32_t target) {
    if (e.abil_id.empty()) return abils_.try_cast(world, caster, e.slot, target);
    const bool at_order = sim::AbilitySystem::cost_at_order();
    const ChargeNeed need = e.charged ? charge_need(world, caster, e.abil_id) : ChargeNeed{};
    sim::CastCost pay = order_cost(world, caster, e.slot, e.abil_id);
    add_charge(world, need, pay);
    if (!abils_.try_cast(world, caster, e.slot, target, false, at_order ? nullptr : &pay)) return false;
    if (at_order) {
        refold_cooldown(world, caster, e.slot, e.abil_id);
        take_charge(world, world.units()[caster].player, need);
    }
    announce(world, caster, e.abil_id, target);
    return true;
}

bool CastPolicy::computer_cast_point(sim::World& world, std::uint32_t caster, const Entry& e, Fixed px, Fixed py) {
    if (e.abil_id.empty()) return abils_.try_cast_point(world, caster, e.slot, px, py);
    const bool at_order = sim::AbilitySystem::cost_at_order();
    const ChargeNeed need = e.charged ? charge_need(world, caster, e.abil_id) : ChargeNeed{};
    sim::CastCost pay = order_cost(world, caster, e.slot, e.abil_id);
    add_charge(world, need, pay);
    if (!abils_.try_cast_point(world, caster, e.slot, px, py, false, at_order ? nullptr : &pay)) return false;
    if (at_order) {
        refold_cooldown(world, caster, e.slot, e.abil_id);
        take_charge(world, world.units()[caster].player, need);
    }
    announce_point(caster, e.abil_id, px, py);
    return true;
}

bool CastPolicy::pass_on(sim::World& world, std::uint32_t carrier) {
    const std::vector<std::uint32_t> hold = world.passengers(carrier);
    if (hold.empty()) return false;
    for (const std::string& abil : cat_->array_links("CUnit", world.units()[carrier].catalog_id, "AbilArray")) {
        const data::Catalog::Entry* own = cat_->find("CAbil", abil);
        if (!own || own->tag != "CAbilRedirectInstant") continue;
        const std::string handed = cat_->scalar("CAbil", abil, "Abil").value_or("");
        for (const std::uint32_t id : hold)
            for (const Entry& e : entries_) {
                if (!e.self_cast || e.abil_id != handed || e.unit_id != world.units()[id].catalog_id) continue;
                if (!abils_.castable(world, id, e.slot, id) || !button_allows(id, e)) continue;
                if (!enemy_within(world, world.units()[carrier], e.engage_range)) continue;
                if (cast_now(world, carrier, abil, carrier)) return true;
            }
    }
    return false;
}

bool CastPolicy::target_seen(const sim::World& world, const sim::Unit& caster, const sim::Unit& t, const std::string& abil_id, bool by_script) const {
    static const bool kOld = std::getenv("OMC_CAST_UNSEEN_OLD") != nullptr;
    if (kOld || caster.id == t.id || world.are_allied(t.player, caster.player)) return true;
    if (!world.hidden_from(caster.player, t) && world.visible_to(caster.player, t)) return true;
    const std::string filters = cat_->scalar("CAbil", abil_id, "TargetFilters").value_or("");
    if (("," + filters.substr(0, filters.find(';')) + ",").find(",Visible,") != std::string::npos) return false;
    return by_script || (t.attributes & sim::kAttrStructure) != 0;
}

std::string CastPolicy::computer_requirement(const std::string& abil_id) const {
    static const bool kOld = std::getenv("OMC_AI_CAST_REQUIREMENT_OLD") != nullptr;
    return kOld ? std::string() : cat_->button_requirement(abil_id, "Execute");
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
    Entry e = computer_entry(world, unit_id, abil_id, *b);
    e.point_cast = (eff_kind == sim::EffectKind::CreatePersistent ||
                    eff_kind == sim::EffectKind::EnumArea);
    if (e.point_cast) e.aoe_radius = rn ? rn->radius : b->def.radius;
    e.button_req = computer_requirement(abil_id);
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
    Entry e = computer_entry(world, unit_id, abil_id, *b);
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

std::uint32_t CastPolicy::repair_target(const sim::World& world, const sim::Unit& worker, const Entry& e) {
    const sim::OrderType order = worker.orders.empty() ? sim::OrderType::Idle : worker.orders.front().type;
    if (order != sim::OrderType::Idle && order != sim::OrderType::AttackMove && order != sim::OrderType::Patrol) return sim::kNoTarget;
    if (worker.constructing || worker.construct_target != sim::kNoTarget || worker.mine_cd.raw() > 0) return sim::kNoTarget;
    std::uint32_t best = sim::kNoTarget;
    Fixed best_d2;
    for (const sim::Unit& o : world.units()) {
        if (o.loaded || !world.repair_target_ok(worker.id, o.id) || !autocast_filter_ok(world, worker, o, e.autocast_filter)) continue;
        const Fixed dx = o.x - worker.x, dy = o.y - worker.y, reach = e.engage_range + worker.radius + o.radius;
        const Fixed d2 = dx * dx + dy * dy;
        if (d2 > reach * reach || (best != sim::kNoTarget && d2 >= best_d2)) continue;
        best = o.id;
        best_d2 = d2;
    }
    return best;
}

bool CastPolicy::start_repair(sim::World& world, std::uint32_t worker, const Entry& e) {
    const sim::Unit& u = world.units()[worker];
    const std::uint32_t target = repair_target(world, u, e);
    if (target == sim::kNoTarget) return false;
    const bool resumes = !u.orders.empty();
    const sim::Order before = resumes ? u.orders.front() : sim::Order{};
    sim::Order repair;
    repair.type = sim::OrderType::Repair;
    repair.target = target;
    if (!world.issue(worker, repair, false, false)) return false;
    if (resumes) world.issue(worker, before, true, false);
    return true;
}

CastPolicy::Entry CastPolicy::repair_entry(const data::Catalog& cat, const std::string& unit_id, const std::string& abil) {
    const auto ac = cat.ability_autocast(abil);
    Entry e;
    e.unit_id = unit_id;
    e.abil_id = abil;
    e.repair = true;
    e.range = e.engage_range = Fixed::from_double(ac.range);
    e.autocast_filter = parse_autocast_filter(cat, abil);
    e.target_filter = parse_target_filter(cat, abil);
    e.button_req = cat.button_requirement(abil, "Execute");
    e.autocast_default_on = ac.on_by_default;
    return e;
}

static bool repairs_without_effect(const data::Catalog& cat, const std::string& abil) {
    static const bool kOld = std::getenv("OMC_REPAIR_AUTOCAST_OLD") != nullptr || std::getenv("OMC_REPAIR_ORDER_OLD") != nullptr;
    if (kOld) return false;
    const data::Catalog::Entry* e = cat.find("CAbil", abil);
    return e && (e->tag == "CAbilRepair" || is_repair_ability(cat, abil));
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
        if (const data::Catalog::Entry* te = cat_->find("CAbil", abil); te && te->tag == "CAbilBehavior") {
            static const bool kToggleOld = std::getenv("OMC_AI_TOGGLE_OLD") != nullptr;
            if (kToggleOld) continue;
            Entry t;
            t.unit_id = unit_id;
            t.toggle = true;
            t.abil_id = abil;
            t.range = t.engage_range = Fixed::from_double(ac.range);
            t.autocast_filter = parse_autocast_filter(*cat_, abil);
            t.button_req = cat_->button_requirement(abil, "On");
            t.autocast_default_on = ac.on_by_default;
            out.push_back(std::move(t));
            continue;
        }
        auto b = make_ability(*cat_, abil);
        note_reduced(abil, b);
        if (!b) {
            if (repairs_without_effect(*cat_, abil)) out.push_back(repair_entry(*cat_, unit_id, abil));
            continue;
        }
        Entry e = book_entry(world, unit_id, *b);
        effect_abil_[abils_.effect_of(e.slot)] = abil;
        if (!kLockOnOld) {
            compile_autocast_validators(*cat_, abil, e.autocast_ops, e.autocast_roots);
            e.button_req = cat_->button_requirement(abil, "Execute");
        }
        e.autocast_filter = parse_autocast_filter(*cat_, abil);
        e.target_filter = parse_target_filter(*cat_, abil);
        if (OMC_ENV_ONCE("OMC_AUTOCAST_VISIBLE_OLD")) e.autocast_filter.visible = false;
        if (OMC_ENV_ONCE("OMC_AUTOCAST_ALLY_OLD")) {
            const bool vis = e.autocast_filter.visible;
            e.autocast_filter = AutoCastFilter{};
            e.autocast_filter.visible = vis;
        }
        e.charged = !OMC_ENV_ONCE("OMC_AUTOCAST_CHARGE_OLD") && data::ability_cost_charge(*cat_, abil).found;
        e.support = ac.targets_allies;
        e.acquire_attackers = ac.acquire_attackers;
        e.helps_allies = e.support && !OMC_ENV_ONCE("OMC_HEAL_ALLIES_OLD") && autocast_reaches_allies(*cat_, abil);
        e.engage_range = Fixed::from_double(ac.range);
        e.range = e.engage_range;
        e.abil_id = abil;
        if (const data::Catalog::Entry* ae = cat_->find("CAbil", abil); !kCardOnlyOld && ae && ae->tag == "CAbilEffectInstant")
            e.instant_self = true;
        static const bool kRepairOld = std::getenv("OMC_REPAIR_ORDER_OLD") != nullptr;
        e.repair = !kRepairOld && is_repair_ability(*cat_, abil);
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

float CastPolicy::unused_fraction(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const {
    const sim::Unit& u = world.units()[caster_id];
    if (u.ability_cd.empty() && u.defer_cd.empty()) return 0.0f;
    const sim::Fixed left = sim::ScriptAccess::group_cooldown(world, caster_id, ability_clock(*cat_, abil_id));
    if (left.raw() <= 0) return 0.0f;
    const sim::Fixed authored = ability_cooldown_sec(*cat_, abil_id), whole = player_cooldown(world, caster_id, abil_id, authored);
    if (authored.raw() <= 0) return 0.0f;
    return std::min(1.0f, float(left.to_double() / (whole.raw() > 0 ? whole : authored).to_double()));
}

std::optional<AbilityBuild> CastPolicy::build_ability(sim::World& world, const data::Catalog& cat, const std::string& unit_id,
                                                      const std::string& abil_id) {
    auto b = make_ability(cat, abil_id);
    note_reduced(abil_id, b);
    if (!b) return b;
    if ((b->def.kind == sim::EffectKind::CreateUnit || b->def.kind == sim::EffectKind::PhaseShift) &&
        !b->spawn_unit.empty() && b->def.spawn_proto < 0) {
        sim::Unit proto = make_unit(cat, b->spawn_unit, 0);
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
            const data::HarvestSpec hs = cat.harvest_spec(b->spawn_unit);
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
            b->tree[std::size_t(sp.first)].spawn_proto = world.add_spawn_proto(make_unit(cat, sp.second, 0));
    if (!b->tree_salvage.empty()) {
        const data::UnitCost uc = data::unit_cost(cat, unit_id);
        for (int32_t k : b->tree_salvage)
            if (k >= 0 && k < int32_t(b->tree.size())) {
                b->tree[std::size_t(k)].mineral_cost = uc.minerals;
                b->tree[std::size_t(k)].gas_cost = uc.gas;
            }
    }
    return b;
}

const data::Catalog& CastPolicy::catalog_of(const sim::World& world, std::int32_t player, const std::string& abil_id) const {
    const AbilityUpgrades::Written* own = upgrades_.written(*cat_, world, player, abil_id);
    return own ? *own->catalog : *cat_;
}

static bool untagged(const std::optional<AbilityBuild>& b) {
    return b && std::all_of(b->tree.begin(), b->tree.end(), [](const sim::EffectNode& n) { return n.frame_tag == 0; });
}

bool CastPolicy::flat_shape(const data::Catalog& cat, const std::string& abil_id, const std::string& writes) {
    const std::string key = abil_id + '\x1f' + writes;
    auto at = flat_shapes_.find(key);
    if (at == flat_shapes_.end()) at = flat_shapes_.emplace(key, untagged(make_ability(cat, abil_id))).first;
    return at->second;
}

const CastPolicy::Variant* CastPolicy::variant(sim::World& world, const sim::Unit& caster, const std::string& abil_id) {
    if (world.researched(caster.player).empty()) return nullptr;
    const bool flat = flat_shape(*cat_, abil_id, {});
    const AbilityUpgrades::Written* own = upgrades_.written(*cat_, world, caster.player, abil_id, flat);
    if (own && flat && !flat_shape(*own->catalog, abil_id, own->writes)) own = upgrades_.written(*cat_, world, caster.player, abil_id);
    if (!own) return nullptr;
    const std::string key = caster.catalog_id + '\x1f' + abil_id + '\x1f' + own->writes;
    const auto at = variants_.find(key);
    if (at != variants_.end()) return at->second.effect >= 0 ? &at->second : nullptr;
    const Entry* base = book_ability(world, caster.catalog_id, abil_id);
    const std::optional<AbilityBuild> b = base ? build_ability(world, *own->catalog, caster.catalog_id, abil_id) : std::nullopt;
    Variant& v = variants_[key];
    if (!b) return nullptr;
    v.effect = register_ability(world, *b);
    sim::RuleAccess::hide_variant(world, v.effect);
    v.entry = *base;
    v.entry.range = b->def.range;
    v.entry.nearest = b->nearest;
    return &v;
}

std::int32_t CastPolicy::cast_variant(sim::World& world, const sim::Unit& caster, std::int32_t effect) {
    const std::string& abil = abil_of_effect(effect);
    const Variant* own = abil.empty() ? nullptr : variant(world, caster, abil);
    return own ? own->effect : effect;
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
    auto b = build_ability(world, *cat_, unit_id, abil_id);
    if (!b) return nullptr;
    Entry e = book_entry(world, unit_id, *b);
    effect_abil_[abils_.effect_of(e.slot)] = abil_id;
    static const bool kButtonOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (!kButtonOld) e.button_req = cat_->button_requirement(abil_id, "Execute");
    e.abil_id = abil_id;
    e.requires_creep = b->spawn_requires_creep;
    e.requires_spawner = b->requires_spawner_target;
    e.target_filter = parse_target_filter(*cat_, abil_id);
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < int32_t(b->tree.size());
    const sim::EffectKind kind = has_tree ? b->tree[b->tree_root].kind : b->def.kind;
    if (kind == sim::EffectKind::UseCalldown && has_tree && !OMC_ENV_ONCE("OMC_CALLDOWN_STOCK_OLD"))
        std::tie(e.calldown_unit, e.calldown_count) = std::tie(b->tree[b->tree_root].calldown_unit, b->tree[b->tree_root].calldown_count);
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

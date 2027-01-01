#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

constexpr int kExecuteStage = -3;
constexpr int kUserControl = 1;
constexpr int kTreeDepth = 6;
constexpr int kTagSize = 24;

double number(const std::string& s) { return s.empty() ? 0.0 : std::atof(s.c_str()); }

}

void MissionScript::read_pickup_checks(const std::string& id, Pickup& p, int depth) const {
    const data::Catalog::Entry* e = depth < kTreeDepth ? cat_->find("CValidator", id) : nullptr;
    if (!e) return;
    if (e->tag == "CValidatorCombine") {
        for (const std::string& part : cat_->array_links("CValidator", id, "CombineArray")) read_pickup_checks(part, p, depth + 1);
    } else if (e->tag == "CValidatorUnitType") {
        if (cat_->scalar("CValidator", id, "Find").value_or("1") == "0")
            p.not_types.push_back(cat_->scalar("CValidator", id, "Value").value_or(""));
    } else if (e->tag == "CValidatorPlayerCompareType") {
        if (cat_->scalar("CValidator", id, "Value").value_or("") == "User") p.need_user = true;
    }
}

void MissionScript::read_pickup_effect(const std::string& id, Pickup& p, int depth) const {
    const data::Catalog::Entry* e = depth < kTreeDepth && !id.empty() ? cat_->find("CEffect", id) : nullptr;
    if (!e) return;
    if (e->tag == "CEffectSet") {
        for (const std::string& part : cat_->array_links("CEffect", id, "EffectArray")) read_pickup_effect(part, p, depth + 1);
    } else if (e->tag == "CEffectCreatePersistent") {
        for (const std::string& part : cat_->array_links("CEffect", id, "PeriodicEffectArray")) read_pickup_effect(part, p, depth + 1);
    } else if (e->tag == "CEffectModifyPlayer") {
        p.texts.push_back("Button/Tooltip/" + id + "Text");
        for (const core::XmlNode& n : cat_->resolved("CEffect", id)) {
            const std::string *index = n.attr("index"), *value = n.attr("value");
            if (n.name != "Resources" || !index || !value) continue;
            if (*index == "Minerals") p.minerals += int(number(*value));
            if (*index == "Vespene") p.gas += int(number(*value));
        }
    } else if (e->tag == "CEffectDamage") {
        for (const core::XmlNode& n : cat_->resolved("CEffect", id)) {
            const std::string *index = n.attr("index"), *value = n.attr("value");
            if (n.name == "Flags" && index && value && *index == "Kill" && *value == "1") p.removes = true;
        }
    }
}

const std::vector<MissionScript::Pickup>& MissionScript::pickups_of(const std::string& type) {
    const auto known = pickups_.find(type);
    if (known != pickups_.end()) return known->second;
    std::vector<Pickup> out;
    for (const std::string& abil : cat_->array_links("CUnit", type, "AbilArray")) {
        const data::Catalog::Entry* e = cat_->find("CAbil", abil);
        if (!e || e->tag != "CAbilEffectTarget" || abil.rfind("Pickup", 0) != 0) continue;
        const data::AbilityAutocast ac = cat_->ability_autocast(abil);
        if (!ac.offered || !ac.on_by_default || ac.range <= 0.0) continue;
        Pickup p;
        p.ability = abil;
        p.range = ac.range;
        p.filter = app::parse_autocast_filter(*cat_, abil);
        for (const std::string& v : cat_->array_links("CAbil", abil, "AutoCastValidatorArray")) read_pickup_checks(v, p, 0);
        for (const std::string& f : cat_->array_links("CAbil", abil, "Effect")) read_pickup_effect(f, p, 0);
        out.push_back(std::move(p));
    }
    return pickups_.emplace(type, std::move(out)).first->second;
}

std::uint32_t MissionScript::pickup_taker(const sim::Unit& item, const Pickup& p) const {
    std::uint32_t best = sim::kNoTarget;
    double nearest = 0.0;
    for (const sim::Unit& o : world_.units()) {
        if (!o.alive || o.hidden || o.loaded || o.id == item.id) continue;
        const int owner = script_player(o.player);
        if (p.need_user && (owner < 0 || owner >= int(player_control_.size()) || player_control_[std::size_t(owner)] != kUserControl)) continue;
        if ((o.attributes & p.filter.req_attr) != p.filter.req_attr || (o.attributes & p.filter.exc_attr) != 0) continue;
        const std::uint8_t plane = o.flying ? 2 : 1;
        if ((p.filter.req_plane != 0 && (p.filter.req_plane & plane) == 0) || (p.filter.exc_plane & plane) != 0) continue;
        const double reach = p.range + item.radius.to_double() + o.radius.to_double();
        const double dx = (o.x - item.x).to_double(), dy = (o.y - item.y).to_double();
        const double d = dx * dx + dy * dy;
        if (d > reach * reach || (best != sim::kNoTarget && d >= nearest)) continue;
        if (p.filter.exc_invulnerable && world_.is_invulnerable(o)) continue;
        if (std::find(p.not_types.begin(), p.not_types.end(), o.catalog_id) != p.not_types.end()) continue;
        best = o.id;
        nearest = d;
    }
    return best;
}

void MissionScript::show_payment(const sim::Unit& item, const Pickup& p) {
    const std::int64_t tick = rt_.vm().now();
    for (const std::string& key : p.texts) {
        const std::string* text = cat_->strings().find(key);
        if (!text) continue;
        const std::int32_t tag = tags_.create_at(*text, kTagSize, {item.x, item.y, {}}, kAllPlayers, tick);
        tags_.set_velocity(tag, {{}, sim::Fixed::from_ratio(1, 2), {}}, tick);
        tags_.set_life(tag, 2 * script::Vm::kTicksPerSecond, tick);
    }
    SoundPlay how;
    how.sound = app::install_ids::kSoundPay;
    if (heard_) heard_->play(how);
}

void MissionScript::scan_pickups() {
    static const bool old = std::getenv("OMC_ITEM_PICKUP_OLD") != nullptr;
    if (old || !cat_ || rt_.vm().first_run_version()) return;
    for (; pickups_seen_ < world_.units().size(); ++pickups_seen_)
        if (const sim::Unit& u = world_.units()[pickups_seen_]; !pickups_of(u.catalog_id).empty()) items_.push_back({u.id, 0});
    const std::int64_t now = rt_.vm().now();
    for (std::size_t k = 0; k < items_.size();) {
        const std::uint32_t id = items_[k].unit;
        if (!world_.units()[id].alive) {
            items_.erase(items_.begin() + std::ptrdiff_t(k));
            continue;
        }
        const std::int64_t ready = items_[k].ready;
        ++k;
        if (now < ready || world_.units()[id].hidden) continue;
        const std::vector<Pickup> all = pickups_of(world_.units()[id].catalog_id);
        for (const Pickup& p : all) {
            const std::uint32_t taker = pickup_taker(world_.units()[id], p);
            if (taker == sim::kNoTarget) continue;
            items_[k - 1].ready = now + script::Vm::kTicksPerSecond / 2;
            rt_.log("item_taken", world_.units()[id].catalog_id + " " + p.ability);
            fire_ability_event(unit_handle(id), p.ability, 0, kExecuteStage, unit_handle(taker));
            if (!world_.units()[id].alive) break;
            if (p.minerals != 0 || p.gas != 0) {
                auto& purse = world_.player(world_.units()[taker].player);
                purse.minerals += p.minerals;
                purse.gas += p.gas;
                show_payment(world_.units()[id], p);
            }
            if (p.removes) {
                if (id < alive_.size()) alive_[id] = 0;
                world_.unit(id).alive = false;
                break;
            }
        }
    }
}

}

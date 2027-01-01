#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>
#include <string>

#include "omc/rules/ability.hpp"
#include "omc/rules/addon_kind.hpp"
#include "omc/rules/command_gate.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/room_noises.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/data/catalog.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/custom_resource.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool env_on(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

std::string lower(std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

constexpr double kPi = 3.14159265358979323846;

double pct(sim::Fixed v, sim::Fixed m) { return m.raw() > 0 ? v.to_double() * 100.0 / m.to_double() : 0.0; }

}

bool MissionScript::unit_values_old() const {
    static const bool kOld = env_on("OMC_SCRIPT_UNIT_VALUES_OLD");
    return kOld || rt_.vm().first_run_version();
}

static double unit_prop(const sim::Unit& u, std::int64_t prop, bool old) {
    double v = 0;
    switch (prop) {
        case 0: case 38: v = u.hp.to_double(); break;
        case 1: case 43: v = pct(u.hp, u.hp_max); break;
        case 2: v = u.hp_max.to_double(); break;
        case 3: v = u.life_regen.to_double(); break;
        case 4: case 39: v = u.energy.to_double(); break;
        case 5: case 44: v = pct(u.energy, u.energy_max); break;
        case 6: v = u.energy_max.to_double(); break;
        case 7: v = u.energy_regen.to_double(); break;
        case 8: case 40: v = u.shields.to_double(); break;
        case 9: case 45: v = pct(u.shields, u.shields_max); break;
        case 10: v = u.shields_max.to_double(); break;
        case 11: v = u.shield_regen_rate.to_double(); break;
        case 12: v = old ? 0.0 : u.supply_uses.to_double(); break;
        case 13: v = old ? 0.0 : u.supply_provides.to_double(); break;
        case 14: v = double(u.kills); break;
        case 15: v = (u.hp + u.shields).to_double(); break;
        case 16: v = pct(u.hp + u.shields, u.hp_max + u.shields_max); break;
        case 17: v = (u.hp_max + u.shields_max).to_double(); break;
        case 20: case 41: v = u.speed.to_double(); break;
        case 42: v = u.cur_speed.to_double(); break;
        case 22: v = double(u.resource_left); break;
        case 23: v = u.radius.to_double(); break;
        case 35: v = u.armor.to_double(); break;
        case 36: v = u.shield_armor.to_double(); break;
        default: v = 0; break;
    }
    return v;
}

const std::vector<std::string>& MissionScript::default_behaviors(const std::string& type) {
    auto it = default_behaviors_.find(type);
    if (it != default_behaviors_.end()) return it->second;
    std::vector<std::string> v;
    if (cat_) {
        try {
            v = cat_->array_links("CUnit", type, "BehaviorArray");
        } catch (const std::exception&) {
        }
    }
    return default_behaviors_.emplace(type, std::move(v)).first->second;
}

int& MissionScript::behavior_count(std::int64_t handle, const std::string& name) {
    auto key = std::make_pair(handle, name);
    auto it = behaviors_.find(key);
    if (it != behaviors_.end()) return it->second;
    const std::vector<std::string>& d = default_behaviors(unit_type(handle));
    const int seed = std::find(d.begin(), d.end(), name) != d.end() ? 1 : 0;
    return behaviors_.emplace(key, seed).first->second;
}

bool MissionScript::cloaked_by(const sim::Unit& u, const std::string& name) const {
    if (!u.cloaked || !cat_ || !cat_->cloak_drain(name)) return false;
    for (const std::string& ab : cat_->array_links("CUnit", u.catalog_id, "AbilArray")) {
        const std::vector<std::string> on = cat_->array_links("CAbil", ab, "BehaviorArray");
        if (std::find(on.begin(), on.end(), name) != on.end()) return true;
    }
    return false;
}

std::int64_t MissionScript::held_behavior(std::int64_t handle, const std::string& name) {
    const sim::Unit* u = unit(handle);
    if (!u || name.empty() || unit_values_old()) return behavior_count(handle, name);
    const auto it = behaviors_.find(std::make_pair(handle, name));
    const std::vector<std::string>& d = default_behaviors(unit_type(handle));
    const int script = it != behaviors_.end() ? it->second : std::find(d.begin(), d.end(), name) != d.end() ? 1 : 0;
    const bool taken_off = it != behaviors_.end() && script <= 0;
    const sim::HeldBehavior h = sim::ScriptAccess::behavior(world_, std::uint32_t(handle - 1), app::behavior_id_hash(name));
    const int held = h.applied + (taken_off ? 0 : h.innate);
    if (held > 0) return std::max(held, h.max_stack > 0 ? std::min(script, h.max_stack) : script);
    if (cloaked_by(*u, name)) return 1;
    if (cat_ && u->carrying > 0 && u->carry_kind == 0 && u->carry_source < world_.units().size() &&
        cat_->resource_carry_behavior(world_.units()[u->carry_source].catalog_id) == name)
        return 1;
    const auto ref = beh_refs_.find(name);
    const bool built = h.built || (ref != beh_refs_.end() && ref->second >= 0);
    return built ? 0 : script;
}

bool MissionScript::carries_ability(const sim::Unit& u, const std::string& lower_name) const {
    const std::string var = u.burrowed ? cat_->burrowed_variant(u.catalog_id) : std::string();
    const std::string lifted = u.flying ? cat_->liftoff_target(u.catalog_id) : std::string();
    for (const std::string& id : {u.catalog_id, u.burrow_catalog_id, var, lifted}) {
        if (id.empty()) continue;
        for (const std::string& ab : cat_->array_links("CUnit", id, "AbilArray"))
            if (lower(ab) == lower_name) return true;
    }
    return false;
}

bool MissionScript::give_ability_order(std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target, bool has_point,
                                       double x, double y, bool queued) {
    if (!ability_order_) return false;
    const std::size_t taps = world_.tap_orders_of(id), forms = sim::ScriptAccess::forms_begun(world_, id);
    if (!ability_order_(id, abil, cmd, target, has_point, x, y, queued)) return false;
    const bool told_later = natives_.watching && !sim::morph_stages_old() && sim::ScriptAccess::forms_begun(world_, id) != forms;
    if (!ability_orders_held_ && !told_later && world_.tap_orders_of(id) == taps)
        fire_ability_event(unit_handle(id), abil, cmd, -3, target != sim::kNoTarget ? unit_handle(target) : 0);
    return true;
}

static bool hangar_autocast(sim::World& world, const data::Catalog* cat, std::uint32_t id, const std::string& abil, bool on) {
    static const bool old = env_on("OMC_SCRIPT_HANGAR_AUTO_OLD");
    const data::Catalog::Entry* e = old || !cat ? nullptr : cat->find("CAbil", abil);
    return e && e->tag == "CAbilArmMagazine" && !cat->calldown_magazine(abil) && world.set_hangar_auto_build(id, on, true);
}

template <class Rule>
static Rule autocast_rule(const data::Catalog& cat, const std::string& ability) {
    Rule ac;
    ac.ability = ability;
    ac.range = cat.ability_autocast(ability).range;
    const app::AutoCastFilter f = app::parse_autocast_filter(cat, ability);
    ac.req_attr = f.req_attr;
    ac.exc_attr = f.exc_attr;
    ac.req_plane = f.req_plane;
    ac.exc_plane = f.exc_plane;
    ac.visible = f.visible;
    for (const std::string& v : cat.array_links("CAbil", ability, "AutoCastValidatorArray")) {
        const data::Catalog::Entry* ve = cat.find("CValidator", v);
        if (ve && ve->tag == "CValidatorUnitType" && cat.scalar("CValidator", v, "Find").value_or("1") == "0")
            if (auto t = cat.scalar("CValidator", v, "Value"); t && !t->empty()) ac.not_types.push_back(*t);
    }
    return ac;
}

namespace {

std::string refused_order_text(const sim::World& world, std::uint32_t id, const sim::Unit& u, const OrderObj& o, double tx, double ty) {
    const sim::Fixed x = sim::Fixed::from_double(tx), y = sim::Fixed::from_double(ty);
    std::string out = o.ability + "," + std::to_string(o.cmd) + " " + u.catalog_id + " p" + std::to_string(u.player);
    if (u.burrowed) out += " burrowed";
    if (world.is_burrowing(id)) out += " burrowing";
    if (o.ability.find("CrawlerRoot") != std::string::npos)
        out += " at " + std::to_string(tx) + "," + std::to_string(ty) + " creep " + std::to_string(int(world.creep().is_creep(x, y)));
    if (o.kind == 1)
        out += " power " + std::to_string(world.power_level_at(x, y, u.player)) + " bank " +
               (u.player >= 0 ? std::to_string(world.player(u.player).minerals) : std::string("none"));
    return out;
}

}

bool MissionScript::carry_out_order(std::int64_t handle, const OrderObj& order, int queue, bool lone) {
    static const bool kLoneOld = env_on("OMC_SCRIPT_LONE_MOVE_OLD");
    sim::Unit* su = unit(handle);
    const OrderObj* o = &order;
    if (!su || !su->alive) return false;
    const std::uint32_t id = std::uint32_t(handle - 1);
    if (o->autocast >= 0) {
        if (!rt_.vm().first_run_version() && hangar_autocast(world_, cat_, id, o->ability, o->autocast != 0))
            return ++wstats_.autocasts_set > 0;
        if (!cat_ || !cat_->ability_autocast(o->ability).offered) {
            ++wstats_.autocasts_refused;
            rt_.log("autocast_refused", o->ability);
            return false;
        }
        if (o->autocast) {
            autocast_[id] = autocast_rule<Autocast>(*cat_, o->ability);
            static const bool kCardOld = env_on("OMC_MISSION_AUTOCAST_OLD");
            if (card_autocast_ && !kCardOld) card_autocast_(id, o->ability, true);
        } else {
            autocast_.erase(id);
            if (card_autocast_) card_autocast_(id, o->ability, false);
        }
        ++wstats_.autocasts_set;
        return true;
    }
    if (queue == 0) sim::ScriptAccess::drop_hangar_switch(world_, id);
    const auto note_order = [&](std::string what) {
        ++wstats_.orders_issued;
        if (ordered_.size() < 4096) ordered_.push_back({handle, su->x.to_double(), su->y.to_double(), rt_.vm().now(), std::move(what)});
    };
    const std::string a = lower(o->ability);
    static const bool rules_switch = env_on("OMC_SCRIPT_ORDER_RULES_OLD");
    const bool rules_old = rules_switch || rt_.vm().first_run_version();
    if (queue == 0 && rules_old) release_orders(id);
    const auto taken = [&](bool ok) {
        if (ok && queue == 0 && !rules_old) release_orders(id);
        return ok;
    };
    double tx = o->x, ty = o->y;
    if (o->kind == 3) {
        tx += su->x.to_double();
        ty += su->y.to_double();
    }
    sim::Unit* tu = o->kind == 2 ? unit(o->target) : nullptr;
    if (o->kind == 2 && (!tu || !tu->alive)) return false;
    sim::Order so;
    bool mapped = true;
    if (a.empty() && o->kind != 0 && !env_on("OMC_SCRIPT_SMART_ORDER_OLD")) {
        sim::Order sm = world_.smart_order(id, tu ? std::uint32_t(o->target - 1) : sim::kNoTarget, sim::Fixed::from_double(tx),
                                           sim::Fixed::from_double(ty));
        sm.lone = !kLoneOld && lone && sm.type == sim::OrderType::Move;
        bool ok = false;
        if (queue == 2) {
            su->orders.insert(su->orders.begin(), sm);
            ok = true;
        } else {
            ok = world_.issue(id, sm, queue == 1, true, !env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD"));
        }
        if (ok) {
            note_order("smart,0");
        }
        return taken(ok);
    }
    if (a == "stop") {
        static const bool queued_stop_old = env_on("OMC_SCRIPT_QUEUED_STOP_OLD"), held_stop_old = env_on("OMC_SCRIPT_STOP_HELD_OLD");
        if (queue != 1 || queued_stop_old || su->orders.empty()) world_.stop(id, !held_stop_old && !rt_.vm().first_run_version());
        ++wstats_.orders_issued;
        return taken(true);
    }
    if (a == "move") {
        switch (o->cmd) {
            case 1: so.type = sim::OrderType::Patrol; break;
            case 2: so.type = sim::OrderType::HoldPosition; break;
            case 3: so.type = sim::OrderType::AttackMove; break;
            default:
                so.type = sim::OrderType::Move;
                if (static const bool turn_old = env_on("OMC_SCRIPT_TURN_ORDER_OLD"); o->cmd == 4 && !turn_old) so.phase = sim::kTurnInPlace;
                break;
        }
    } else if (a == "attack") {
        so.type = tu ? sim::OrderType::Attack : sim::OrderType::AttackMove;
    } else if (!env_on("OMC_SCRIPT_CARGO_OLD") && a.size() > 9 && a.compare(a.size() - 9, 9, "transport") == 0 &&
               (o->cmd == 1 || o->cmd == 2) && o->kind != 2) {
        so.type = sim::OrderType::Unload;
    } else {
        mapped = false;
    }
    if ((!mapped || (so.type == sim::OrderType::Unload && !rules_old)) && !a.empty() && cat_ && !env_on("OMC_SCRIPT_NOT_CARRIED_OLD")) {
        if (!carries_ability(*su, a) && cat_->find("CUnit", su->catalog_id)) {
            ++wstats_.orders_not_carried;
            rt_.log("order_not_carried", o->ability + "," + std::to_string(o->cmd) + " " + su->catalog_id + " p" + std::to_string(su->player) +
                                             (su->burrowed ? " burrowed" : ""));
            return false;
        }
    }
    if (!mapped && ability_order_ && !env_on("OMC_SCRIPT_ABIL_ORDER_OLD")) {
        const std::uint32_t tid = tu ? std::uint32_t(o->target - 1) : sim::kNoTarget;
        if (!tu && app::ability_target_mode(*cat_, o->ability) == app::AbilTargetMode::Unit)
            if (const data::Catalog::Entry* e = cat_->find("CAbil", o->ability); e && e->tag == "CAbilEffectTarget")
                note_unsupported("order without its target unit: " + su->catalog_id + " " + o->ability + " " + natives_.mission);
        static const bool kFrontOld = env_on("OMC_SCRIPT_CAST_FRONT_OLD");
        const std::vector<sim::Order> after = queue == 2 && !kFrontOld ? su->orders : std::vector<sim::Order>{};
        const bool done = give_ability_order(id, o->ability, int(o->cmd), tid, o->kind == 1 || o->kind == 3, tx, ty, queue == 1);
        su = unit(handle);
        if (done && !after.empty() && su->orders.size() == 1 && su->orders.front().type == sim::OrderType::Cast)
            su->orders.insert(su->orders.end(), after.begin(), after.end());
        if (done) {
            ++wstats_.ability_orders;
            note_order(o->ability + "," + std::to_string(o->cmd));
            return taken(true);
        }
        if (natives_.thinking.in_thought()) return false;
        ++wstats_.ability_orders_refused;
        rt_.log("order_ability_refused", refused_order_text(world_, id, *su, *o, tx, ty));
    }
    if (!mapped || (o->kind == 0 && so.type != sim::OrderType::HoldPosition && so.type != sim::OrderType::Unload)) {
        ++wstats_.orders_unmapped;
        rt_.log("order_unmapped", o->ability + "," + std::to_string(o->cmd));
        return false;
    }
    if (tu) {
        so.target = std::uint32_t(o->target - 1);
        so.tx = tu->x;
        so.ty = tu->y;
    } else if (o->kind != 0) {
        so.tx = sim::Fixed::from_double(tx);
        so.ty = sim::Fixed::from_double(ty);
    } else {
        so.tx = su->x;
        so.ty = su->y;
    }
    if (so.type == sim::OrderType::Unload && o->cmd == 1 && !unload_command_old() && !rt_.vm().first_run_version()) so.target = id;
    so.lone = !kLoneOld && lone && so.type == sim::OrderType::Move && so.phase == 0 && !tu;
    if (so.type == sim::OrderType::Patrol) world_.start_patrol(id, so, queue == 1 && !rules_old);
    bool ok = false;
    if (queue == 2) {
        su->orders.insert(su->orders.begin(), so);
        ok = true;
    } else {
        static const bool kTriggerOrderOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
        ok = world_.issue(id, so, queue == 1, true, !kTriggerOrderOld);
    }
    if (ok && queue == 0 && so.type == sim::OrderType::Unload) note_unload(id, int(o->cmd));
    if (ok) {
        note_order(o->ability + "," + std::to_string(o->cmd));
    }
    return taken(ok);
}

void MissionScript::bind_cargo() {
    if (env_on("OMC_SCRIPT_CARGO_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("UnitCargoCreate", [this](NativeCall& c) {
        sim::Unit* t = unit(c.i(0));
        std::vector<std::int64_t> made;
        if (!t || !t->alive) {
            last_cargo_ = 0;
            last_cargo_group_ = new_group(made);
            return Value{};
        }
        const std::uint32_t tid = std::uint32_t(c.i(0) - 1);
        const std::string type = c.s(1);
        const int player = t->player;
        for (std::int64_t k = 0; k < c.i(2) && k < 64; ++k) {
            const sim::Fixed x = world_.units()[tid].x, y = world_.units()[tid].y;
            sim::Unit u;
            bool from_data = false;
            if (cat_) {
                try {
                    u = app::make_unit(*cat_, type, player, x, y);
                    from_data = true;
                } catch (const std::exception&) {
                }
            }
            if (!from_data) {
                u.hp = u.hp_max = sim::Fixed::from_int(1);
                u.x = x;
                u.y = y;
                u.cargo_size = 1;
            }
            u.player = player;
            u.alive = true;
            const std::uint32_t id = world_.add_unit(u);
            if (!world_.load_unit(tid, id)) {
                sim::Unit& cu = world_.unit(id);
                cu.loaded = true;
                cu.transport_id = tid;
            }
            if (types_.size() <= id) types_.resize(id + 1);
            if (alive_.size() <= id) alive_.resize(id + 1, 0);
            types_[id] = type;
            alive_[id] = 1;
            made.push_back(unit_handle(id));
            ++created_;
            if (from_data) ++wstats_.units_from_data;
        }
        rt_.log("unit_cargo_create", std::to_string(made.size()) + "x" + type);
        last_cargo_ = made.empty() ? 0 : made.front();
        last_cargo_group_ = new_group(made);
        return Value{};
    });
    vm.bind("UnitCargoLastCreated", [this](NativeCall&) { return Value::of_handle(last_cargo_); });
    vm.bind("UnitCargoLastCreatedGroup", [this](NativeCall&) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(last_cargo_group_);
        return Value::of_handle(new_group(g ? g->units : std::vector<std::int64_t>{}));
    });
    auto cargo_of = [this](std::int64_t h) {
        std::vector<std::int64_t> out;
        sim::Unit* t = unit(h);
        if (!t || !t->alive) return out;
        for (std::uint32_t id : world_.passengers(std::uint32_t(h - 1))) out.push_back(unit_handle(id));
        return out;
    };
    vm.bind("UnitCargoGroup", [this, cargo_of](NativeCall& c) { return Value::of_handle(new_group(cargo_of(c.i(0)))); });
    vm.bind("UnitCargo", [cargo_of](NativeCall& c) {
        const std::vector<std::int64_t> v = cargo_of(c.i(0));
        const std::int64_t k = c.i(1);
        return Value::of_handle(k >= 1 && k <= std::int64_t(v.size()) ? v[std::size_t(k - 1)] : 0);
    });
}

void MissionScript::bind_player_properties() {
    if (env_on("OMC_SCRIPT_PLAYER_PROP_OLD")) return;
    script::Vm& vm = rt_.vm();
    auto modify = [this](std::int64_t player, std::int64_t prop, std::int64_t oper, std::int64_t val) {
        if (player < 0 || player >= 16) return;
        const int wp = world_player(int(player));
        if (wp < 0) return;
        auto apply = [&](std::int64_t cur) {
            const std::int64_t r = oper == 1 ? cur + val : oper == 2 ? cur - val : val;
            return r < 0 ? std::int64_t(0) : r;
        };
        sim::Player& pl = world_.player(wp);
        if (prop == 0) {
            pl.minerals = std::int32_t(apply(pl.minerals));
        } else if (prop == 1) {
            pl.gas = std::int32_t(apply(pl.gas));
        } else if (prop == 6) {
            const auto it = supply_limits_.find(wp);
            const std::int64_t lim = apply(it == supply_limits_.end() ? 200 : it->second);
            supply_limits_[wp] = lim;
            if (world_.supply_ceiling(wp).raw() >= 0) world_.set_supply_ceiling(wp, sim::Fixed::from_int(std::int32_t(lim)));
        } else if (prop == 11 && !env_on("OMC_PLAYER_HANDICAP_OLD")) {
            const auto it = handicap_.find(wp);
            const std::int64_t h = std::max<std::int64_t>(1, apply(it == handicap_.end() ? 100 : it->second));
            handicap_[wp] = int(h);
            scan_handicap();
        } else {
            return;
        }
        rt_.log("player_prop", "p" + std::to_string(player) + " prop " + std::to_string(prop) + " oper " + std::to_string(oper) + " " +
                                   std::to_string(val));
    };
    vm.bind("PlayerModifyPropertyInt", [modify](NativeCall& c) {
        modify(c.i(0), c.i(1), c.i(2), c.i(3));
        return Value{};
    });
    vm.bind("PlayerModifyPropertyFixed", [modify](NativeCall& c) {
        modify(c.i(0), c.i(1), c.i(2), std::int64_t(std::floor(c.f(3))));
        return Value{};
    });
    vm.bind("PlayerGetPropertyInt", [this](NativeCall& c) {
        const std::int64_t player = c.i(0), prop = c.i(1);
        if (player < 0 || player >= 16) return Value::of_int(0);
        const int wp = world_player(int(player));
        if (wp < 0) return Value::of_int(0);
        const sim::Player& pl = world_.player(wp);
        switch (prop) {
            case 0: return Value::of_int(pl.minerals);
            case 1: return Value::of_int(pl.gas);
            case 4: return Value::of_int(std::int64_t(world_.supply_used(wp).to_double()));
            case 5: return Value::of_int(std::int64_t(world_.supply_max(wp).to_double()));
            case 6: {
                const auto it = supply_limits_.find(wp);
                return Value::of_int(it == supply_limits_.end() ? 200 : it->second);
            }
            case 11: {
                const auto it = handicap_.find(wp);
                return Value::of_int(it == handicap_.end() ? 100 : it->second);
            }
            default: break;
        }
        static const bool collected_old = env_on("OMC_SCRIPT_COLLECTED_OLD");
        if (!collected_old && prop == script_const("c_playerPropMineralsCollected", -1)) return Value::of_int(pl.minerals_collected);
        if (!collected_old && prop == script_const("c_playerPropVespeneCollected", -1)) return Value::of_int(pl.gas_collected);
        return Value::of_int(0);
    });
}

void MissionScript::leave_no_fly_zones(sim::Unit& u) const {
    if (no_fly_.empty() || u.radius.raw() <= 0) return;
    const sim::Fixed body = u.inner_radius.raw() > 0 ? u.inner_radius : u.radius;
    auto free = [&](sim::Fixed x, sim::Fixed y) {
        for (const auto& [zx, zy, r] : no_fly_) {
            const std::int64_t dx = (x - zx).raw(), dy = (y - zy).raw(), reach = (r + body).raw();
            if (dx * dx + dy * dy < reach * reach) return false;
        }
        return true;
    };
    if (free(u.x, u.y)) return;
    constexpr int kRing = 24;
    int best = kRing * kRing + 1, bi = 0, bj = 0;
    for (int i = -kRing; i <= kRing; ++i)
        for (int j = -kRing; j <= kRing; ++j)
            if (const int d = i * i + j * j; d < best && free(u.x + u.radius * sim::Fixed::from_int(i), u.y + u.radius * sim::Fixed::from_int(j))) {
                best = d;
                bi = i;
                bj = j;
            }
    u.x = u.x + u.radius * sim::Fixed::from_int(bi);
    u.y = u.y + u.radius * sim::Fixed::from_int(bj);
}

static double making_time(const data::Catalog& cat, const std::string& type) {
    for (const std::string& ability : cat.ids("CAbil")) {
        const data::Catalog::Entry* e = cat.find("CAbil", ability);
        if (!e || e->tag != "CAbilBuild") continue;
        for (const auto& row : cat.ability_info_rows(ability))
            if (row.unit == type && row.time > 0) return row.time;
    }
    return 0;
}

void MissionScript::bind_unit_creation() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitCreate", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(4));
        const std::string type = c.s(1);
        const int player = int(c.i(3));
        const double facing = c.argc > 5 ? c.f(5) : 0.0;
        std::string base = type;
        bool burrowed = false;
        if (cat_ && !env_on("OMC_SCRIPT_BURROWED_CREATE_OLD")) {
            const std::string up = cat_->unburrow_ability(type);
            if (!up.empty())
                if (auto ms = cat_->morph_spec(up); ms && !ms->target.empty() && ms->target != type && cat_->burrowed_variant(ms->target) == type) {
                    base = ms->target;
                    burrowed = true;
                }
        }
        const std::string landed = cat_ && !lofted_type_old() ? cat_->landed_form(type) : std::string();
        if (!landed.empty()) base = landed;
        std::vector<std::int64_t> made;
        const app::PlayerCatalogScope view(natives_.player_catalogs, cat_, world_, world_player(player));
        constexpr std::int64_t kUnderConstruction = 1;
        static const bool complete_old = env_on("OMC_SCRIPT_CREATE_BUILDING_OLD");
        const double making = cat_ && !complete_old && (c.i(2) & kUnderConstruction) ? making_time(*cat_, base) : 0.0;
        if (!OrderRefusals::off() && (c.i(2) & ~std::int64_t(making > 0 ? 3 : 2)) != 0) order_refusals_.note_flag(type, c.i(2));
        for (std::int64_t k = 0; k < c.i(0) && k < 500; ++k) {
            const sim::Fixed x = sim::Fixed::from_double(p ? p->x : 0.0);
            const sim::Fixed y = sim::Fixed::from_double(p ? p->y : 0.0);
            sim::Unit u;
            bool from_data = false;
            if (cat_) {
                try {
                    u = app::make_unit(*cat_, base, player, x, y);
                    from_data = true;
                } catch (const std::exception&) {
                }
            }
            if (from_data && !landed.empty()) u.flying = true;
            if (from_data && burrowed) {
                u.burrowed = true;
                u.cloaked = cat_->unit_flag(type, "Cloaked");
            }
            if (!from_data) {
                u.hp = u.hp_max = sim::Fixed::from_int(1);
                u.x = x;
                u.y = y;
            }
            u.player = world_player(player);
            u.alive = true;
            u.facing = sim::Fixed::from_double((env_on("OMC_SCRIPT_CREATE_FACING_OLD") ? facing : std::remainder(facing, 360.0)) * kPi / 180.0);
            if (!env_on("OMC_SCRIPT_CREATE_FACING_OLD")) u.facing_random = false;
            constexpr std::int64_t kAnyPlace = 2;
            if (from_data && (c.i(2) & kAnyPlace) == 0 && (u.flying || u.glides) && !env_on("OMC_SCRIPT_PLACE_OLD")) leave_no_fly_zones(u);
            if (from_data && (c.i(2) & kAnyPlace) == 0 && !rt_.vm().first_run_version()) take_ground(world_, u);
            const std::uint32_t id = world_.add_unit(u);
            if (types_.size() <= id) types_.resize(id + 1);
            if (alive_.size() <= id) alive_.resize(id + 1, 0);
            types_[id] = type;
            alive_[id] = 1;
            made.push_back(unit_handle(id));
            ++created_;
            if (from_data) ++wstats_.units_from_data;
            if (from_data && !rt_.vm().first_run_version()) {
                sim::ScriptAccess::hold_ground(world_, id);
                app::join_created_addon(*cat_, world_, id);
            }
            if (from_data && making > 0)
                world_.start_construction(id, sim::Fixed::from_double(making), std::max(sim::Fixed::from_raw(u.hp_max.raw() / 10), sim::Fixed::from_int(1)));
        }
        if (!env_on("OMC_HANDICAP_BIRTH_OLD")) scan_handicap();
        rt_.log("unit_create", std::to_string(made.size()) + "x" + type + " p" + std::to_string(player));
        last_created_ = made.empty() ? 0 : made.front();
        last_created_group_ = new_group(made);
        return Value::of_handle(last_created_group_);
    });
}

static constexpr std::int64_t kPropHeight = 19;

void MissionScript::bind_unit_properties() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitGetPropertyFixed", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (u && c.i(1) == kPropHeight && room_rules_) return Value::of_fixed(height_of(c.i(0)));
        return Value::of_fixed(u ? unit_prop(*u, c.i(1), unit_values_old()) : 0.0);
    });
    vm.bind("UnitTypeGetProperty", [this](NativeCall& c) {
        const std::string type = c.s(0);
        auto it = type_protos_.find(type);
        if (it == type_protos_.end()) {
            sim::Unit proto;
            if (cat_) {
                try {
                    proto = app::make_unit(*cat_, type, 0);
                } catch (const std::exception&) {
                }
            }
            it = type_protos_.emplace(type, std::move(proto)).first;
        }
        return Value::of_fixed(unit_prop(it->second, c.i(1), unit_values_old()));
    });
    if (!env_on("OMC_SCRIPT_TYPE_COST_OLD"))
        vm.bind("UnitTypeGetCost", [this](NativeCall& c) {
            const std::string type = c.s(0);
            auto it = type_protos_.find(type);
            if (it == type_protos_.end()) {
                if (!cat_) return Value::of_int(0);
                sim::Unit proto;
                try {
                    proto = app::make_unit(*cat_, type, 0);
                } catch (const std::exception&) {
                    return Value::of_int(0);
                }
                it = type_protos_.emplace(type, std::move(proto)).first;
            }
            const std::int64_t kind = c.i(1);
            const std::int64_t m = it->second.cost_minerals, g = it->second.cost_gas;
            return Value::of_int(kind == 0 ? m : kind == 1 ? g : kind == 4 ? m + g : 0);
        });
    const auto write_most = [this](sim::Unit& u, double value, bool shields) {
        sim::Fixed& most = shields ? u.shields_max : u.hp_max;
        sim::Fixed& now = shields ? u.shields : u.hp;
        const bool known = u.id < handicap_seen_.size() && u.whole_life.raw() != 0;
        most = sim::Fixed::from_double(std::max(0.0, value));
        if (known && !env_on("OMC_HANDICAP_BIRTH_OLD")) {
            HandicapSeen& s = handicap_seen_[u.id];
            const auto it = handicap_.find(u.player);
            (shields ? s.base_sh : s.base_hp) = most;
            if (it != handicap_.end()) most = sim::Fixed::from_raw(std::int32_t(std::int64_t(most.raw()) * it->second / 100));
            (shields ? s.set_sh : s.set_hp) = most;
            (shields ? u.whole_shields : u.whole_life) = shields ? s.base_sh : s.base_hp;
            (shields ? u.lowered_shields : u.lowered_life) = most;
        }
        sim::ScriptAccess::set_value(u, shields ? sim::kScriptShieldsMax : sim::kScriptLifeMax, most);
        if (now > most && (!shields || !env_on("OMC_HANDICAP_BIRTH_OLD"))) now = most;
    };
    vm.bind("UnitSetPropertyFixed", [this, write_most](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        const double v = c.f(2);
        auto clampv = [](double x, sim::Fixed m) {
            return sim::Fixed::from_double(std::clamp(x, 0.0, std::max(0.0, m.to_double())));
        };
        const auto rate = [this, v, u](sim::Fixed& to, sim::ScriptValue which) {
            if (!unit_values_old()) sim::ScriptAccess::set_value(*u, which, to = sim::Fixed::from_double(v));
        };
        switch (c.i(1)) {
            case 3: rate(u->life_regen, sim::kScriptLifeRegen); break;
            case 7: rate(u->energy_regen, sim::kScriptEnergyRegen); break;
            case 11: rate(u->shield_regen_rate, sim::kScriptShieldRegen); break;
            case 0: case 38:
                u->hp = clampv(v, u->hp_max);
                if (u->hp.raw() <= 0) {
                    if (u->alive) sim::ScriptAccess::note_death(world_, *u);
                    u->alive = false;
                }
                break;
            case 1: u->hp = clampv(u->hp_max.to_double() * v / 100.0, u->hp_max); break;
            case 2: write_most(*u, v, false); break;
            case 4: case 39: u->energy = clampv(v, u->energy_max); break;
            case 5: u->energy = clampv(u->energy_max.to_double() * v / 100.0, u->energy_max); break;
            case 6:
                u->energy_max = sim::Fixed::from_double(std::max(0.0, v));
                sim::ScriptAccess::set_value(*u, sim::kScriptEnergyMax, u->energy_max);
                break;
            case 8: case 40: u->shields = clampv(v, u->shields_max); break;
            case 9: u->shields = clampv(u->shields_max.to_double() * v / 100.0, u->shields_max); break;
            case 10: write_most(*u, v, true); break;
            case 14: u->kills = std::int32_t(v); break;
            case kPropHeight:
                if (room_rules_) set_height(c.i(0), v, 0.0);
                break;
            case 20: case 41:
                u->speed = sim::Fixed::from_double(std::max(0.0, v));
                sim::ScriptAccess::set_value(*u, sim::kScriptSpeed, u->speed);
                break;
            case 22: u->resource_left = std::int32_t(v); break;
            default: break;
        }
        return Value{};
    });
}

void MissionScript::bind_unit_behaviors() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitHasBehavior", [this](NativeCall& c) { return Value::of_bool(held_behavior(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitHasBehavior2", [this](NativeCall& c) { return Value::of_bool(held_behavior(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitBehaviorCount", [this](NativeCall& c) { return Value::of_int(held_behavior(c.i(0), c.s(1))); });
    static const bool kBehApplyOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
    auto beh_ref = [this](const std::string& name) {
        auto it = beh_refs_.find(name);
        if (it == beh_refs_.end()) it = beh_refs_.emplace(name, app::behavior_effect(*cat_, world_, name)).first;
        return it->second;
    };
    auto add_beh = [this, beh_ref](NativeCall& c, bool by_unit) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        const std::string name = c.s(1);
        if (held_behavior(c.i(0), name) <= 0) behavior_count(c.i(0), name) = 0;
        behavior_count(c.i(0), name) += std::max<int>(1, int(c.i(3)));
        ++wstats_.behaviors_added;
        if (kBehApplyOld || !cat_) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        if (world_.add_script_behavior(id, beh_ref(name))) {
            ++wstats_.behaviors_applied;
            const sim::Unit* caster = by_unit ? unit(c.i(2)) : nullptr;
            if (!rt_.vm().first_run_version() && (caster || !by_unit))
                sim::ScriptAccess::credit_behavior(world_, id, beh_ref(name), caster ? caster->id : sim::kNoTarget,
                                                   caster ? caster->player : world_player(int(c.i(2))));
        }
        if (app::apply_wander_behavior(*cat_, world_.unit(id), name)) ++wstats_.wanders_started;
        const std::string w = cat_->behavior_weapon_enable(name);
        if (!w.empty() && app::arm_enabled_weapon(*cat_, world_.unit(id), w, world_.unit_refold()) && world_.set_weapon_toggle(id, true, false))
            ++wstats_.weapons_enabled;
        return Value{};
    };
    vm.bind("UnitBehaviorAdd", [add_beh](NativeCall& c) { return add_beh(c, true); });
    vm.bind("UnitBehaviorAddPlayer", [add_beh](NativeCall& c) { return add_beh(c, false); });
    auto remove_beh = [this, beh_ref](NativeCall& c, std::size_t count_arg) {
        const std::string name = c.s(1);
        int& n = behavior_count(c.i(0), name);
        const std::int64_t k = c.i(int(count_arg));
        n = k < 0 ? 0 : std::max<int>(0, n - int(std::max<std::int64_t>(1, k)));
        if (const auto bar = room_.bars.find(c.i(0)); n <= 0 && bar != room_.bars.end() && bar->second.behavior == name) room_.bars.erase(bar);
        if (n > 0 || kBehApplyOld || !cat_ || !unit(c.i(0))) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        const int innate = rt_.vm().first_run_version() ? 0 : sim::ScriptAccess::remove_innate(world_, id, app::behavior_id_hash(name));
        if (world_.remove_script_behavior(id, beh_ref(name)) + innate > 0) ++wstats_.behaviors_removed;
        if (!cat_->behavior_weapon_enable(name).empty() && world_.unit(id).has_toggle_wpn) world_.set_weapon_toggle(id, false);
        if (const data::Catalog::Entry* we = cat_->find("CBehavior", name); we && we->tag == "CBehaviorWander")
            world_.unit(id).wander_range = sim::Fixed();
        return Value{};
    };
    vm.bind("UnitBehaviorRemove", [remove_beh](NativeCall& c) { return remove_beh(c, 2); });
    vm.bind("UnitBehaviorRemovePlayer", [remove_beh](NativeCall& c) { return remove_beh(c, 3); });
}

void MissionScript::bind_orders() {
    script::Vm& vm = rt_.vm();
    auto new_order = [this](const std::string& abil, int cmd, int kind, double x, double y, std::int64_t target) {
        auto o = std::make_unique<OrderObj>();
        o->ability = abil;
        o->cmd = cmd;
        o->kind = kind;
        o->x = x;
        o->y = y;
        o->target = target;
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    };
    auto abil_of = [this](std::int64_t h, std::string& a, int& cmd) {
        const script::AbilCmdObj* ac = rt_.vm().as<script::AbilCmdObj>(h);
        a = ac ? ac->ability : std::string();
        cmd = ac ? ac->index : 0;
    };
    vm.bind("Order", [abil_of, new_order](NativeCall& c) {
        std::string a;
        int cmd = 0;
        abil_of(c.i(0), a, cmd);
        return new_order(a, cmd, 0, 0, 0, 0);
    });
    vm.bind("OrderTargetingPoint", [this, abil_of, new_order](NativeCall& c) {
        std::string a;
        int cmd = 0;
        abil_of(c.i(0), a, cmd);
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        return new_order(a, cmd, 1, p ? p->x : 0.0, p ? p->y : 0.0, 0);
    });
    vm.bind("OrderTargetingRelativePoint", [this, abil_of, new_order](NativeCall& c) {
        std::string a;
        int cmd = 0;
        abil_of(c.i(0), a, cmd);
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        return new_order(a, cmd, 3, p ? p->x : 0.0, p ? p->y : 0.0, 0);
    });
    vm.bind("OrderTargetingUnit", [abil_of, new_order](NativeCall& c) {
        std::string a;
        int cmd = 0;
        abil_of(c.i(0), a, cmd);
        return new_order(a, cmd, 2, 0, 0, c.i(1));
    });
    if (!env_on("OMC_SCRIPT_AUTOCAST_OLD"))
        vm.bind("OrderSetAutoCast", [this, abil_of](NativeCall& c) {
            auto o = std::make_unique<OrderObj>();
            abil_of(c.i(0), o->ability, o->cmd);
            o->autocast = c.b(1) ? 1 : 0;
            return Value::of_handle(rt_.vm().add_object(std::move(o)));
        });
    vm.bind("OrderGetAbilityCommand", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(0));
        auto a = std::make_unique<script::AbilCmdObj>();
        if (o) {
            a->ability = o->ability;
            a->index = o->cmd;
        }
        return Value::of_handle(rt_.vm().add_object(std::move(a)));
    });
    vm.bind("OrderGetTargetPoint", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(0));
        return Value::of_handle(rt_.make_point(o ? o->x : 0.0, o ? o->y : 0.0));
    });
    vm.bind("OrderGetTargetUnit", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(0));
        return Value::of_handle(o ? o->target : 0);
    });
    vm.bind("OrderSetTargetPoint", [this](NativeCall& c) {
        OrderObj* o = rt_.vm().as<OrderObj>(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (o && p) {
            o->kind = 1;
            o->targets.clear();
            o->x = p->x;
            o->y = p->y;
        }
        return Value{};
    });
    vm.bind("OrderSetTargetUnit", [this](NativeCall& c) {
        if (OrderObj* o = rt_.vm().as<OrderObj>(c.i(0))) {
            o->kind = 2;
            o->target = c.i(1);
            o->targets.clear();
        }
        return Value{};
    });
}

void MissionScript::bind_unit_orders() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitIssueOrder", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
        return Value::of_bool(o && issue_unit_order(c.i(0), *o, int(c.i(2))));
    });
    vm.bind("UnitOrderCount", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        return Value::of_int(u ? std::int64_t(u->orders.size()) : 0);
    });
    vm.bind("UnitOrderHasAbil", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value::of_bool(false);
        const std::string a = lower(c.s(1));
        const bool basic = a == "move" || a == "attack" || a == "stop";
        const data::Catalog::Entry* ae = cat_ && !basic ? cat_->find("CAbil", c.s(1)) : nullptr;
        const std::string tag = ae ? ae->tag : std::string();
        static const bool cast_old = env_on("OMC_SCRIPT_ORDER_CAST_OLD");
        bool unknown = false;
        for (const sim::Order& o : u->orders) {
            const bool mv = o.type == sim::OrderType::Move || o.type == sim::OrderType::Patrol ||
                            o.type == sim::OrderType::HoldPosition;
            const bool at = o.type == sim::OrderType::Attack || o.type == sim::OrderType::AttackMove;
            if ((a == "move" && mv) || (a == "attack" && at)) return Value::of_bool(true);
            const bool by_type = (o.type == sim::OrderType::Gather && tag == "CAbilHarvest") ||
                                 (o.type == sim::OrderType::Repair && tag == "CAbilRepair") ||
                                 ((o.type == sim::OrderType::Load || o.type == sim::OrderType::Unload) && tag == "CAbilTransport");
            if (by_type && carries_ability(*u, a)) return Value::of_bool(true);
            const std::string cast = o.type == sim::OrderType::Cast && !cast_old ? lower(order_ability(*u, o)) : std::string();
            if (!cast.empty() && cast == a) return Value::of_bool(true);
            if (!basic && o.type != sim::OrderType::Idle && !mv && !at && cast.empty()) unknown = true;
        }
        if (!basic && (unknown || world_.queue_count(std::uint32_t(c.i(0) - 1)) > 0))
            note_unsupported("UnitOrderHasAbil " + c.s(1) + " answered false");
        return Value::of_bool(false);
    });
    vm.bind("UnitOrderIsValid", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
        const sim::Unit* u = unit(c.i(0));
        if (!o || !u || !u->alive) return Value::of_bool(false);
        if (o->kind == 2) {
            const sim::Unit* t = unit(o->target);
            if (!t || !t->alive) return Value::of_bool(false);
        }
        const std::string a = lower(o->ability);
        const bool basic = a == "move" || a == "attack" || a == "stop";
        if (cat_ && !a.empty() && cat_->find("CUnit", u->catalog_id)) {
            if (!carries_ability(*u, a)) return Value::of_bool(false);
            static const bool always = env_on("OMC_ORDER_VALID_OLD");
            if (!basic && !always && o->autocast < 0) {
                const std::uint32_t id = u->id;
                if (ability_booker_ && cat_->find("CAbil", o->ability)) ability_booker_(id, o->ability);
                if (order_refusals_.lacks(id, o->ability, int(o->cmd))) return Value::of_bool(false);
            }
            if (!basic) note_unsupported("UnitOrderIsValid " + o->ability + (always || !order_refusals_.knows_lacks() ? " cost, cooldown and target rules" : " target rules"));
            return Value::of_bool(true);
        }
        if (!basic) note_unsupported("UnitOrderIsValid " + (a.empty() ? std::string("-") : o->ability) + " answered false");
        return Value::of_bool(basic);
    });
}

Value MissionScript::new_actor(const std::string& name, std::int64_t unit, bool main, bool scope) {
    ++wstats_.actor_calls;
    auto o = std::make_unique<ActorObj>();
    o->name = name;
    o->unit = unit;
    o->main = main;
    o->scope = scope;
    return Value::of_handle(rt_.vm().add_object(std::move(o)));
}

std::int64_t MissionScript::actor_unit(std::int64_t handle) const {
    const ActorObj* a = rt_.vm().as<ActorObj>(handle);
    return a ? a->unit : 0;
}

void MissionScript::tell_actor(std::int64_t unit, const std::string& name, const std::string& msg) {
    if (!actor_message_ || unit <= 0 || !this->unit(unit)) return;
    if (actor_message_(std::uint32_t(unit - 1), name, msg)) {
        ++wstats_.actor_messages_applied;
        if (!name.empty()) rt_.log("actor_message", std::to_string(unit - 1) + " " + name + " " + msg);
        return;
    }
    ++wstats_.actor_messages_dropped;
    rt_.log("actor_message_dropped", (name.empty() ? std::string("::Main") : name) + " " + msg + (this->unit(unit)->alive ? "" : " (dead unit)"));
}

static bool loose_old() { return native_switch("OMC_LOOSE_ACTORS_OLD"); }

static std::int64_t noise_host(const ActorObj& a) {
    if (a.unit > 0 || a.doodad) return a.unit > 0 ? a.unit : -std::int64_t(a.doodad);
    return a.created && !a.point && !a.region && !loose_old() ? loose_host(a.created) : 0;
}

static std::string scope_key(const std::string& name, std::int64_t unit) { return name + "@" + std::to_string(unit); }

static bool place_loose(ActorRefs& refs, ScriptSounds* sounds, const ActorObj& a, const std::string& message) {
    const std::int64_t host = noise_host(a);
    if (host > kLooseHost) return false;
    std::string words = message;
    for (char& c : words)
        if (c == ',' || c == '{' || c == '}') c = ' ';
    std::istringstream in(words);
    std::string verb;
    in >> verb;
    std::vector<double> n;
    for (double v = 0.0; in >> v;) n.push_back(v);
    if (verb == "SetHeight" && n.size() == 1) {
        const auto at = refs.places.find(host);
        if (at == refs.places.end()) return false;
        at->second[2] = n[0];
        return true;
    }
    if ((verb != "SetPosition" && verb != "SetPositionH") || n.size() < 2) return false;
    refs.places[host] = {n[0], n[1], n.size() > 2 ? n[2] : 0.0};
    if (sounds) sounds->place_noise(host, sim::Fixed::from_double(n[0]), sim::Fixed::from_double(n[1]));
    return true;
}

static bool follow_ref(const ActorRefs& refs, ActorObj& a) {
    if (a.unit || a.point || a.doodad || a.region || a.created) return false;
    const ActorRef* ref = refs.find(a.name);
    if (!ref) return false;
    a.name = ref->actor;
    a.point = ref->point;
    a.unit = std::max<std::int64_t>(ref->host, 0);
    const bool loose = ref->host <= kLooseHost;
    a.doodad = loose ? 0 : int(std::max<std::int64_t>(-ref->host, 0));
    a.main = a.unit > 0 && a.name.empty();
    a.created = loose ? loose_host(ref->host) : a.unit > 0 && !a.main ? 1 : 0;
    return true;
}

static ActorRef ref_to(const ActorObj& a) {
    ActorRef to;
    to.host = noise_host(a);
    to.point = a.point;
    if (!a.main && !a.scope && (a.unit <= 0 || a.created)) to.actor = a.name;
    return to;
}

static bool set_ref(ActorRefs& refs, const ActorObj* a, const ActorObj* last, const std::string& message) {
    std::istringstream words(message);
    std::string verb, scoped, what;
    words >> verb >> scoped >> what;
    const std::string name = scope_actor(scoped) && a && a->unit > 0 && !loose_old() ? scope_key(scoped, a->unit) : global_actor(scoped);
    if ((verb != "RefSet" && verb != "RefClear") || name.empty()) return false;
    ActorRef to;
    if (verb == "RefSet") {
        if (what == "::Self" && a) to = ref_to(*a);
        else if (what == "::Host" && a && a->unit > 0 && !a->main) to.host = a->unit;
        else if (what == "::LastCreated" && last) to = ref_to(*last);
        else if (!what.empty() && what.compare(0, 2, "::") != 0 && a && a->unit > 0) to = {a->unit, what, 0};
        if (!to.set()) return false;
    }
    refs.names[name] = to;
    return true;
}

void MissionScript::bind_actors() {
    script::Vm& vm = rt_.vm();
    const auto named_actor = [this](const std::string& name) {
        const Value v = new_actor(name, 0, false, false);
        if (global_actor(name).empty() || global_refs_old()) return v;
        start_room_noises(false);
        if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) follow_ref(natives_.refs, *a);
        return v;
    };
    const bool actor_old = env_on("OMC_SCRIPT_ACTOR_OLD");
    auto deliver = [this, actor_old](std::int64_t unit, const std::string& name, const std::string& msg) {
        if (!actor_old) tell_actor(unit, name, msg);
    };
    const bool point_old = env_on("OMC_SCRIPT_POINT_MODEL_OLD");
    vm.bind("ActorCreate", [this, deliver, point_old](NativeCall& c) {
        const std::int64_t u = actor_unit(c.i(0));
        if (u <= 0 && c.s(1) == "TriggerModel" && !c.s(2).empty() && point_create_ && !point_old) {
            const Value v = new_actor("TriggerModel", 0, false, false);
            if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) {
                a->created = v.i;
                a->point = point_create_(c.s(2));
                if (a->point != 0) ++wstats_.point_models_created;
            }
            last_actor_ = v.i;
            return v;
        }
        const bool hosted_model = c.s(1) == "ModelHosted" && !c.s(2).empty() && !env_on("OMC_SCRIPT_HOSTED_MODEL_OLD");
        const std::string name = hosted_model ? c.s(2) : c.s(1);
        const Value v = new_actor(name, u, false, false);
        if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) a->created = v.i;
        last_actor_ = v.i;
        if (!hosted_model && !loose_old() && !global_refs_old() && cat_ && name != "SiteHosted") {
            const std::int64_t host = u > 0 ? u : loose_host(v.i);
            BirthLog told;
            bear_one({cat_, u > 0 ? nullptr : heard_.get(), room_.whole_map, false}, natives_.refs, {host, name, {}, {}, 0.0, false}, told);
            for (const auto& [kind, text] : told) rt_.log(kind, text);
        }
        if (name == "SiteHosted") last_site_ = c.s(2);
        if (u > 0 && name != "SiteHosted")
            deliver(u, name, hosted_model ? "CreateModel " + (last_site_.empty() ? std::string("Ref_Origin") : last_site_) : std::string("Create"));
        return v;
    });
    vm.bind("ActorFrom", [this, named_actor](NativeCall& c) {
        if (c.s(0) == "::LastCreated" && last_actor_ != 0) {
            ++wstats_.actor_calls;
            return Value::of_handle(last_actor_);
        }
        return named_actor(c.s(0));
    });
    const auto from_scope = [this, named_actor](NativeCall& c) {
        const std::string n = c.s(1);
        const std::int64_t u = actor_unit(c.i(0));
        if (!loose_old() && n == "::LastCreated" && last_actor_ != 0) {
            ++wstats_.actor_calls;
            return Value::of_handle(last_actor_);
        }
        if (!loose_old() && !global_actor(n).empty()) return named_actor(n);
        if (loose_old() || !scope_actor(n) || !unit(u)) return new_actor(n, u, n == "::Main", false);
        ActorRef to{u, n, 0};
        const auto set = natives_.refs.names.find(scope_key(n, u));
        if (set != natives_.refs.names.end()) to = set->second;
        else if (std::string child; cat_ && scoped_child(*cat_, unit_type(u), n, child)) to.actor = child;
        const Value v = new_actor(to.actor, std::max<std::int64_t>(to.host, 0), to.host > 0 && to.actor.empty(), false);
        if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) {
            a->point = to.point;
            if (to.host <= kLooseHost) a->created = loose_host(to.host);
            else if (to.host > 0 && !a->main) a->created = v.i;
            else if (to.host < 0) a->doodad = int(-to.host);
        }
        return v;
    };
    vm.bind("ActorFromScope", from_scope);
    vm.bind("ActorFromActor", from_scope);
    vm.bind("ActorScopeFromUnit", [this](NativeCall& c) { return new_actor("unit#" + std::to_string(c.i(0)), c.i(0), false, true); });
    vm.bind("ActorScopeFrom", [this](NativeCall& c) {
        if (c.s(0) == "::LastCreated" && last_actor_ != 0) {
            ++wstats_.actor_calls;
            return Value::of_handle(last_actor_);
        }
        return new_actor(c.s(0), 0, false, true);
    });
}

void MissionScript::bind_actor_messages() {
    script::Vm& vm = rt_.vm();
    const bool actor_old = env_on("OMC_SCRIPT_ACTOR_OLD");
    auto deliver = [this, actor_old](std::int64_t unit, const std::string& name, const std::string& msg) {
        if (!actor_old) tell_actor(unit, name, msg);
    };
    const bool doodad_old = env_on("OMC_SCRIPT_DOODAD_ACTOR_OLD");
    auto send = [this, deliver, doodad_old](std::int64_t h, const std::string& msg) {
        ++wstats_.actor_calls;
        const std::size_t sp = msg.find(' ');
        ++actor_msgs_[msg.substr(0, sp)];
        const ActorObj* a = rt_.vm().as<ActorObj>(h);
        ActorObj found;
        if (a && !global_refs_old()) {
            found = *a;
            if (follow_ref(natives_.refs, found)) a = &found;
            if (set_ref(natives_.refs, a, rt_.vm().as<ActorObj>(last_actor_), msg)) return Value{};
            const std::int64_t host = noise_host(*a);
            if (place_loose(natives_.refs, heard_.get(), *a, msg)) return Value{};
            const auto placed = a->name.compare(0, 7, "doodad#") == 0 ? doodads_.find(a->doodad) : doodads_.end();
            const std::string& actor = placed == doodads_.end() ? a->name : placed->second;
            if (heard_ && host && heard_->has_noise(host, actor)) {
                if (!heard_->tell_noise(host, actor, msg)) note_unsupported("room noise " + msg);
                return Value{};
            }
        }
        if (a && a->point != 0 && point_send_) {
            ++wstats_.point_messages_sent;
            point_send_(a->point, msg);
            return Value{};
        }
        if (a && a->doodad != 0 && doodad_message_ && !doodad_old) {
            ++wstats_.doodad_messages_sent;
            wstats_.doodad_targets += doodad_message_(std::vector<int>{a->doodad}, msg);
            return Value{};
        }
        if (a && tell_portrait(a->name, msg)) return Value{};
        if (a && !loose_old() && !a->unit && !global_actor(a->name).empty() && actor_message_ && actor_message_(sim::kNoTarget, a->name, msg)) {
            ++wstats_.actor_messages_applied;
            return Value{};
        }
        if (a && a->unit <= 0 && a->point == 0 && a->doodad == 0 && !a->region && !a->name.empty() && !a->main && !a->scope) {
            ++wstats_.named_actor_unresolved;
            rt_.log("actor_unresolved", a->name + " " + msg);
        }
        if (!a || a->unit <= 0 || tell_film(a->unit, msg)) return Value{};
        if (a->main || a->scope) deliver(a->unit, std::string(), msg);
        else if (a->created && a->name != "SiteHosted") deliver(a->unit, a->name, msg);
        return Value{};
    };
    vm.bind("ActorSend", [send](NativeCall& c) { return send(c.i(0), c.s(1)); });
    vm.bind("ActorSendTo", [send](NativeCall& c) { return send(c.i(0), c.s(2)); });
    vm.bind("ActorScopeSend", [send](NativeCall& c) { return send(c.i(0), c.s(1)); });
    vm.bind("ActorScopeFromActor", [](NativeCall& c) { return Value::of_handle(c.i(0)); });
    vm.bind("ActorFromDoodad", [this, doodad_old](NativeCall& c) {
        const DoodadObj* d = rt_.vm().as<DoodadObj>(c.i(0));
        const Value v = new_actor("doodad#" + std::to_string(d ? d->placed_id : 0), 0, false, false);
        if (d && !doodad_old)
            if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) a->doodad = d->placed_id;
        return v;
    });
    vm.bind("ActorRegionCreate", [this](NativeCall& c) {
        const Value v = new_actor(c.s(1), 0, false, false);
        if (ActorObj* a = rt_.vm().as<ActorObj>(v.i)) a->region = c.i(2);
        last_actor_ = v.i;
        return v;
    });
    vm.bind("ActorRegionSend", [this, doodad_old](NativeCall& c) {
        ++wstats_.actor_calls;
        const ActorObj* a = rt_.vm().as<ActorObj>(c.i(0));
        const RegionObj* r = a && a->region ? rt_.vm().as<RegionObj>(a->region) : nullptr;
        const std::string filters = c.s(3);
        if (r && r->entire_map && doodad_message_ && c.s(2) == std::string("Signal ") + app::install_ids::kEventSoundStop && !env_on("OMC_EVENT_SOUND_STOP_OLD"))
            doodad_message_({}, c.s(2));
        if (!r || !doodad_message_ || doodad_old || (!filters.empty() && filters != "Doodad")) return Value{};
        std::vector<std::string> contains;
        const std::string terms = c.s(4);
        std::size_t at = 0;
        while (at <= terms.size()) {
            const std::size_t e = terms.find(';', at);
            std::string t = terms.substr(at, e == std::string::npos ? std::string::npos : e - at);
            while (!t.empty() && t.front() == ' ') t.erase(t.begin());
            if (t.rfind("ScopeContains ", 0) == 0) contains.push_back(t.substr(14));
            if (e == std::string::npos) break;
            at = e + 1;
        }
        std::vector<int> ids;
        for (const auto& [id, pos] : doodad_pos_) {
            if (!r->entire_map && !r->region.contains(pos[0], pos[1])) continue;
            bool ok = contains.empty();
            const auto ty = doodads_.find(id);
            for (const std::string& s : contains)
                if (ty != doodads_.end() && ty->second.find(s) != std::string::npos) ok = true;
            if (ok) ids.push_back(id);
        }
        std::sort(ids.begin(), ids.end());
        const std::string msg = c.s(2);
        ++actor_msgs_[msg.substr(0, msg.find(' '))];
        ++wstats_.doodad_messages_sent;
        if (!ids.empty()) wstats_.doodad_targets += doodad_message_(ids, msg);
        return Value{};
    });
    vm.bind("ActorScopeKill", [this, deliver](NativeCall& c) {
        ++wstats_.actor_calls;
        const ActorObj* a = rt_.vm().as<ActorObj>(c.i(0));
        if (a && a->point != 0 && point_send_) point_send_(a->point, "Destroy");
        if (a && a->unit <= 0 && a->created && !loose_old()) {
            if (heard_) heard_->tell_noise(noise_host(*a), a->name, "Destroy");
            natives_.refs.places.erase(noise_host(*a));
        }
        if (a && a->created && a->unit > 0 && a->name != "SiteHosted") deliver(a->unit, a->name, "Destroy");
        return Value{};
    });
}

void MissionScript::bind_unit_event_values() {
    script::Vm& vm = rt_.vm();
    vm.bind("EventUnitRegion", [](NativeCall& c) { return Value::of_handle(c.th.ev.region); });
    vm.bind("EventUnitTarget", [](NativeCall& c) { return Value::of_handle(c.th.ev.target); });
    vm.bind("EventUnitTargetUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.target); });
    vm.bind("EventUnitOrder", [](NativeCall& c) { return Value::of_handle(c.th.ev.order); });
    vm.bind("EventUnitDamageAmount", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
    vm.bind("EventUnitDamageAttempted", [this](NativeCall& c) {
        return Value::of_fixed(damage_events() && c.th.ev.property >= 0 ? sim::Fixed::from_raw(c.th.ev.property).to_double() : c.th.ev.amount);
    });
    vm.bind("EventUnitDamageSourceUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.other_unit); });
    vm.bind("EventUnitCargo", [](NativeCall& c) { return Value::of_handle(c.th.ev.other_unit); });
    vm.bind("EventUnitDamageSourcePlayer", [](NativeCall& c) { return Value::of_int(c.th.ev.source_player); });
    vm.bind("EventUnitTargetPoint", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        return Value::of_handle(rt_.make_point(o ? o->x : 0.0, o ? o->y : 0.0));
    });
}

void MissionScript::bind_world() {
    if (env_on("OMC_SCRIPT_UNIT_NATIVES_OLD")) return;
    script::Vm& vm = rt_.vm();
    bind_cargo();
    bind_player_properties();
    bind_unit_creation();
    bind_unit_properties();
    bind_unit_behaviors();

    vm.bind("WorldHeight", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!p || !height_) return Value::of_fixed(0);
        return Value::of_fixed(height_(p->x, p->y));
    });

    bind_orders();
    bind_unit_orders();
    bind_actors();
    bind_actor_messages();
    bind_unit_event_values();
    bind_waves();
    bind_revealers();
}

void MissionScript::enable_placed_larvae() {
    if (!cat_ || env_on("OMC_PLACED_LARVA_OLD")) return;
    std::map<std::string, std::int32_t> proto_idx;
    double release_period = 0.0;
    std::vector<std::uint32_t> halls;
    for (const auto& entry : placed_to_world_) halls.push_back(entry.second);
    std::sort(halls.begin(), halls.end());
    for (const std::uint32_t wid : halls) {
        if (wid >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[wid];
        if (!u.alive || u.constructing || u.spawner_proto >= 0 || (u.attributes & sim::kAttrStructure) == 0) continue;
        const auto sb = cat_->unit_spawn_behavior(u.catalog_id);
        if (!sb) continue;
        auto it = proto_idx.find(sb->unit);
        if (it == proto_idx.end()) {
            sim::Unit larva;
            try {
                larva = app::make_unit(*cat_, sb->unit, 0);
            } catch (const std::exception&) {
                continue;
            }
            const std::int32_t idx = world_.add_spawn_proto(larva);
            if (!sb->offsets.empty()) world_.set_spawn_offsets(idx, app::spawn_slots_of(*sb));
            it = proto_idx.emplace(sb->unit, idx).first;
        }
        world_.begin_spawner(wid, it->second, sb->max_count, sim::Fixed::from_double(sb->period), sb->hard_cap);
        if (sb->release_period > 0) release_period = sb->release_period;
        ++wstats_.larva_halls;
    }
    if (proto_idx.empty()) return;
    if (release_period > 0) world_.set_inject_release(sim::Fixed::from_double(release_period));
    try {
        world_.set_larva_egg_proto(world_.add_spawn_proto(app::make_unit(*cat_, "Egg", 0)));
    } catch (const std::exception&) {
    }
}

void MissionScript::convert_placed_burrowed() {
    if (!cat_ || env_on("OMC_PLACED_BURROWED_OLD")) return;
    std::vector<std::uint32_t> placed;
    for (const auto& entry : placed_to_world_) placed.push_back(entry.second);
    if (!env_on("OMC_PLACED_ORDER_OLD") && !rt_.vm().first_run_version()) std::sort(placed.begin(), placed.end());
    for (const std::uint32_t wid : placed) {
        if (wid >= world_.units().size() || wid >= types_.size()) continue;
        const std::string& type = types_[wid];
        sim::Unit& u = world_.unit(wid);
        if (!u.alive || u.burrowed || u.catalog_id != type) continue;
        static const bool kLiftedOld = env_on("OMC_PLACED_LIFTED_OLD");
        if (!kLiftedOld && (u.attributes & sim::kAttrStructure) != 0) {
            std::string ground;
            for (const std::string& ab : cat_->array_links("CUnit", type, "AbilArray")) {
                const data::Catalog::Entry* ae = cat_->find("CAbil", ab);
                if (!ae || ae->tag != "CAbilMorphPlacement") continue;
                const auto lm = cat_->morph_spec(ab);
                if (lm && !lm->target.empty() && lm->target != type) ground = lm->target;
                break;
            }
            if (!ground.empty()) {
                sim::Unit n;
                try {
                    n = app::make_unit(*cat_, ground, u.player, u.x, u.y);
                } catch (const std::exception&) {
                    continue;
                }
                n.id = u.id;
                n.alive = true;
                n.hidden = u.hidden;
                n.facing = u.facing;
                if (u.hp_max.raw() > 0 && u.hp < u.hp_max) n.hp = n.hp_max * u.hp / u.hp_max;
                u = n;
                world_.lift_off(u.id);
                rt_.log("placed_lifted", type + " " + ground);
                continue;
            }
        }
        const std::string up = cat_->unburrow_ability(type);
        if (up.empty()) continue;
        const auto ms = cat_->morph_spec(up);
        if (!ms || ms->target.empty() || ms->target == type || cat_->burrowed_variant(ms->target) != type) continue;
        sim::Unit n;
        try {
            n = app::make_unit(*cat_, ms->target, u.player, u.x, u.y);
        } catch (const std::exception&) {
            continue;
        }
        n.id = u.id;
        n.alive = true;
        n.hidden = u.hidden;
        n.facing = u.facing;
        n.burrowed = true;
        n.cloaked = cat_->unit_flag(type, "Cloaked");
        u = n;
        ++wstats_.placed_burrowed;
    }
}

void MissionScript::scan_autocast() {
    if (autocast_.empty() || !cat_ || !ability_order_) return;
    const std::vector<sim::Unit>& all = world_.units();
    for (auto it = autocast_.begin(); it != autocast_.end();) {
        const std::uint32_t id = it->first;
        if (id >= all.size() || !all[id].alive) {
            it = autocast_.erase(it);
            continue;
        }
        const Autocast& ac = it->second;
        const sim::Unit& u = all[id];
        const RepairScan repair = scan_repair(id, ac);
        it = repair == RepairScan::OnCard ? autocast_.erase(it) : std::next(it);
        if (repair != RepairScan::Other) continue;
        if (!u.burrowed || u.hidden || u.loaded || world_.is_burrowing(id)) continue;
        const std::string variant = cat_->burrowed_variant(u.catalog_id);
        if (ac.ability != cat_->unburrow_ability(u.catalog_id) && (variant.empty() || ac.ability != cat_->unburrow_ability(variant)))
            continue;
        const double ux = u.x.to_double(), uy = u.y.to_double();
        const sim::Fixed own = sim::Fixed::from_double(ac.range);
        const sim::Fixed grown = world_.effect_field(u.player, app::behavior_id_hash(ac.ability), sim::kFieldAutocastRange, 0, own);
        const double range = grown == own ? ac.range : grown.to_double();
        bool found = false;
        for (const sim::Unit& o : all) {
            if (!o.alive || o.hidden || o.loaded || o.id == u.id) continue;
            if (script_player(o.player) <= 0 || world_.are_allied(o.player, u.player)) continue;
            if ((o.attributes & ac.req_attr) != ac.req_attr || (o.attributes & ac.exc_attr) != 0) continue;
            const std::uint8_t plane = o.flying ? 2 : 1;
            if ((ac.req_plane != 0 && (ac.req_plane & plane) == 0) || (ac.exc_plane & plane) != 0) continue;
            const double reach = range + u.radius.to_double() + o.radius.to_double();
            const double dx = o.x.to_double() - ux, dy = o.y.to_double() - uy;
            if (dx * dx + dy * dy > reach * reach) continue;
            if (ac.visible) {
                if ((o.burrowed || o.cloaked_effective()) && !world_.revealed_to(u.player, o.id)) continue;
                if (!world_.visible_to(u.player, o)) continue;
            }
            bool excluded = false;
            if (!ac.not_types.empty()) {
                const std::string alias = cat_->scalar("CUnit", o.catalog_id, "SelectAlias").value_or("");
                for (const std::string& t : ac.not_types)
                    if (t == o.catalog_id || t == alias) excluded = true;
            }
            if (excluded) continue;
            found = true;
            break;
        }
        if (!found) continue;
        if (ability_order_(id, ac.ability, 0, sim::kNoTarget, false, 0.0, 0.0, false)) {
            ++wstats_.autocasts_fired;
            rt_.log("autocast_fired", ac.ability);
        }
    }
}

std::int64_t MissionScript::create_revealer(int script_player, std::int64_t region) {
    if (env_on("OMC_SCRIPT_REVEALER_OLD") || env_on("OMC_SCRIPT_UNIT_NATIVES_OLD")) return 0;
    Revealer r{script_player, region, true, false};
    const RegionObj* o = rt_.vm().as<RegionObj>(region);
    const int w = int(world_.nav().width()), h = int(world_.nav().height());
    if (o && w > 0 && h > 0) {
        std::vector<std::uint8_t> cells(std::size_t(w) * std::size_t(h), 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (o->entire_map || o->region.contains(float(x) + 0.5f, float(y) + 0.5f))
                    cells[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 1;
        r.world_id = world_.add_script_revealer(world_player(r.player), w, h, std::move(cells));
        ++wstats_.revealers_applied;
    }
    revealers_.push_back(r);
    return std::int64_t(revealers_.size());
}

void MissionScript::expire_reveals() {
    if (timed_reveals_.empty()) return;
    const std::int64_t now = rt_.vm().now();
    for (std::size_t i = 0; i < timed_reveals_.size();) {
        if (timed_reveals_[i].second > now) {
            ++i;
            continue;
        }
        const std::int64_t id = timed_reveals_[i].first;
        if (id >= 1 && id <= std::int64_t(revealers_.size())) {
            Revealer& r = revealers_[std::size_t(id - 1)];
            r.destroyed = true;
            world_.remove_script_revealer(r.world_id);
        }
        timed_reveals_.erase(timed_reveals_.begin() + std::ptrdiff_t(i));
    }
}

void MissionScript::bind_revealers() {
    if (env_on("OMC_SCRIPT_REVEALER_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("VisRevealerCreate", [this](NativeCall& c) { return Value::of_int(create_revealer(int(c.i(0)), c.i(1))); });
    vm.bind("VisRevealerEnable", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(revealers_.size())) {
            Revealer& r = revealers_[std::size_t(id - 1)];
            r.enabled = c.b(1);
            world_.set_script_revealer(r.world_id, r.enabled);
        }
        return Value{};
    });
    vm.bind("VisRevealerDestroy", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(revealers_.size())) {
            Revealer& r = revealers_[std::size_t(id - 1)];
            r.destroyed = true;
            world_.remove_script_revealer(r.world_id);
        }
        return Value{};
    });
    if (env_on("OMC_SCRIPT_QUERIES_OLD")) return;
    if (!env_on("OMC_SCRIPT_NATIVES4_OLD")) {
        if (!env_on("OMC_SCRIPT_CREEP_MODIFY_OLD"))
            vm.bind("CreepModify", [this](NativeCall& c) {
                const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(0));
                if (!p) return Value{};
                world_.creep().stamp_disc_world(sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y), int(std::clamp<std::int64_t>(script::whole_number(c.f(1)), -1, world_.creep().grid().width() + world_.creep().grid().height())), c.b(2));
                return Value{};
            });
        vm.bind("VisEnable", [this](NativeCall& c) {
            const std::int64_t type = c.i(0);
            if (type == 0) vis_mask_on_ = c.b(1);
            else if (type == 1) vis_fog_on_ = c.b(1);
            return Value{};
        });
        vm.bind("TechTreeRestrictionsEnable", [this](NativeCall& c) {
            const int player = world_player(int(c.i(0)));
            if (cat_ && c.b(1)) rules::hold_back_marked_commands(world_, *cat_, player);
            world_.set_restrictions_enabled(player, c.b(1));
            if (c.b(1)) open_suppressed(player);
            return Value{};
        });
        vm.bind("TechTreeRestrictionsEnabled", [this](NativeCall& c) {
            return Value::of_bool(!world_.restrictions_off(world_player(int(c.i(0)))));
        });
        vm.bind("UnitTypeTestFlag", [this](NativeCall& c) {
            if (!cat_) return Value::of_bool(false);
            const std::string type = c.s(0);
            for (const core::XmlNode& n : cat_->resolved("CUnit", type)) {
                if (n.name != "FlagArray" || n.attr_or("value", "") != "1") continue;
                const script::Value* g = rt_.vm().global("c_unitFlag" + n.attr_or("index", ""));
                if (g && g->i == c.i(1)) return Value::of_bool(true);
            }
            return Value::of_bool(false);
        });
    }
    constexpr double kPiLocal = 3.14159265358979323846;
    vm.bind("VisRevealArea", [this](NativeCall& c) {
        const std::int64_t id = create_revealer(int(c.i(0)), c.i(1));
        const double secs = c.f(2);
        if (secs > 0.0) timed_reveals_.emplace_back(id, rt_.vm().now() + std::max<std::int64_t>(1, script::whole_number(secs * script::Vm::kTicksPerSecond)));
        return Value{};
    });
    vm.bind("CreepIsPresent", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(0));
        if (!p) return Value::of_bool(false);
        return Value::of_bool(world_.creep().is_creep(sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y)));
    });
    vm.bind("UnitGetFacing", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        double d = std::fmod(u->facing.to_double() * 180.0 / kPiLocal, 360.0);
        if (d < 0.0) d += 360.0;
        return Value::of_fixed(d);
    });
    vm.bind("UnitSetFacing", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        double r = std::fmod(c.f(1) * kPiLocal / 180.0, 2.0 * kPiLocal);
        if (r > kPiLocal) r -= 2.0 * kPiLocal;
        if (r < -kPiLocal) r += 2.0 * kPiLocal;
        u->facing = sim::Fixed::from_double(r);
        return Value{};
    });
    auto allow = [this](NativeCall& c) {
        world_.set_unit_allowed(world_player(int(c.i(0))), c.s(1), c.b(2));
        return Value{};
    };
    auto is_allowed = [this](NativeCall& c) { return Value::of_bool(world_.unit_allowed(world_player(int(c.i(0))), c.s(1))); };
    vm.bind("TechTreeUpgradeAllow", allow);
    vm.bind("TechTreeUpgradeIsAllowed", is_allowed);
    vm.bind("TechTreeUnitIsAllowed", is_allowed);
    vm.bind("GamePauseAllCharges", [this](NativeCall& c) {
        for (int p = 0; p < 16; ++p) world_.set_charges_paused(p, c.b(0));
        return Value{};
    });
    vm.bind("GamePauseAllCooldowns", [this](NativeCall& c) {
        for (int p = 0; p < 16; ++p) world_.set_cooldowns_paused(p, c.b(0));
        return Value{};
    });
}

}

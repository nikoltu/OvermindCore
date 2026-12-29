#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/script/script_math.hpp"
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

static double unit_prop(const sim::Unit& u, std::int64_t prop) {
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
    const std::size_t taps = world_.tap_orders_of(id);
    if (!ability_order_(id, abil, cmd, target, has_point, x, y, queued)) return false;
    if (!ability_orders_held_ && world_.tap_orders_of(id) == taps)
        fire_ability_event(unit_handle(id), abil, cmd, -3, target != sim::kNoTarget ? unit_handle(target) : 0);
    return true;
}

bool MissionScript::issue_unit_order(std::int64_t handle, const OrderObj& order, int queue) {
    sim::Unit* su = unit(handle);
    const OrderObj* o = &order;
    if (!su || !su->alive) return false;
    const std::uint32_t id = std::uint32_t(handle - 1);
    if (o->autocast >= 0) {
        if (!cat_ || !cat_->ability_autocast(o->ability).offered) {
            ++wstats_.autocasts_refused;
            rt_.log("autocast_refused", o->ability);
            return false;
        }
        if (o->autocast) {
            Autocast& ac = autocast_[id];
            ac = Autocast{};
            ac.ability = o->ability;
            ac.range = cat_->ability_autocast(o->ability).range;
            const app::AutoCastFilter f = app::parse_autocast_filter(*cat_, o->ability);
            ac.req_attr = f.req_attr;
            ac.exc_attr = f.exc_attr;
            ac.req_plane = f.req_plane;
            ac.exc_plane = f.exc_plane;
            ac.visible = f.visible;
            for (const std::string& v : cat_->array_links("CAbil", o->ability, "AutoCastValidatorArray")) {
                const data::Catalog::Entry* ve = cat_->find("CValidator", v);
                if (ve && ve->tag == "CValidatorUnitType" && cat_->scalar("CValidator", v, "Find").value_or("1") == "0")
                    if (auto t = cat_->scalar("CValidator", v, "Value"); t && !t->empty()) ac.not_types.push_back(*t);
            }
        } else
            autocast_.erase(id);
        ++wstats_.autocasts_set;
        return true;
    }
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
        bool ok = false;
        if (queue == 2) {
            su->orders.insert(su->orders.begin(), sm);
            ok = true;
        } else {
            ok = world_.issue(id, sm, queue == 1, true, !env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD"));
        }
        if (ok) {
            ++wstats_.orders_issued;
            if (ordered_.size() < 4096)
                ordered_.push_back({handle, su->x.to_double(), su->y.to_double(), rt_.vm().now(), std::string("smart,0")});
        }
        return taken(ok);
    }
    if (a == "stop") {
        world_.stop(id);
        ++wstats_.orders_issued;
        return taken(true);
    }
    if (a == "move") {
        switch (o->cmd) {
            case 1: so.type = sim::OrderType::Patrol; break;
            case 2: so.type = sim::OrderType::HoldPosition; break;
            case 3: so.type = sim::OrderType::AttackMove; break;
            default: so.type = sim::OrderType::Move; break;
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
        const bool done = give_ability_order(id, o->ability, int(o->cmd), tid, o->kind == 1 || o->kind == 3, tx, ty, queue == 1);
        su = unit(handle);
        if (done) {
            ++wstats_.orders_issued;
            ++wstats_.ability_orders;
            if (ordered_.size() < 4096)
                ordered_.push_back({handle, su->x.to_double(), su->y.to_double(), rt_.vm().now(),
                                    o->ability + "," + std::to_string(o->cmd)});
            return taken(true);
        }
        ++wstats_.ability_orders_refused;
        rt_.log("order_ability_refused", o->ability + "," + std::to_string(o->cmd) + " " + su->catalog_id + " p" + std::to_string(su->player) +
                                             (su->burrowed ? " burrowed" : "") + (world_.is_burrowing(id) ? " burrowing" : "") +
                                             (o->ability.find("CrawlerRoot") != std::string::npos
                                                  ? " at " + std::to_string(tx) + "," + std::to_string(ty) + " creep " +
                                                        std::to_string(int(world_.creep().is_creep(sim::Fixed::from_double(tx), sim::Fixed::from_double(ty))))
                                                  : std::string()));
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
    if (so.type == sim::OrderType::Patrol) world_.start_patrol(id, so, queue == 1 && !rules_old);
    bool ok = false;
    if (queue == 2) {
        su->orders.insert(su->orders.begin(), so);
        ok = true;
    } else {
        static const bool kTriggerOrderOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
        ok = world_.issue(id, so, queue == 1, true, !kTriggerOrderOld);
    }
    if (ok) {
        ++wstats_.orders_issued;
        if (ordered_.size() < 4096)
            ordered_.push_back({handle, su->x.to_double(), su->y.to_double(), rt_.vm().now(),
                                o->ability + "," + std::to_string(o->cmd)});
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
            world_.set_supply_ceiling(wp, sim::Fixed::from_int(std::int32_t(lim)));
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
            default: return Value::of_int(0);
        }
    });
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
        std::vector<std::int64_t> made;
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
            u.facing = sim::Fixed::from_double(facing * kPi / 180.0);
            const std::uint32_t id = world_.add_unit(u);
            if (types_.size() <= id) types_.resize(id + 1);
            if (alive_.size() <= id) alive_.resize(id + 1, 0);
            types_[id] = type;
            alive_[id] = 1;
            made.push_back(unit_handle(id));
            ++created_;
            if (from_data) ++wstats_.units_from_data;
        }
        rt_.log("unit_create", std::to_string(made.size()) + "x" + type + " p" + std::to_string(player));
        last_created_ = made.empty() ? 0 : made.front();
        last_created_group_ = new_group(made);
        return Value::of_handle(last_created_group_);
    });
}

void MissionScript::bind_unit_properties() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitGetPropertyFixed", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        return Value::of_fixed(u ? unit_prop(*u, c.i(1)) : 0.0);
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
        return Value::of_fixed(unit_prop(it->second, c.i(1)));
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
    vm.bind("UnitSetPropertyFixed", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        const double v = c.f(2);
        auto clampv = [](double x, sim::Fixed m) {
            return sim::Fixed::from_double(std::clamp(x, 0.0, std::max(0.0, m.to_double())));
        };
        switch (c.i(1)) {
            case 0: case 38:
                u->hp = clampv(v, u->hp_max);
                if (u->hp.raw() <= 0) u->alive = false;
                break;
            case 1: u->hp = clampv(u->hp_max.to_double() * v / 100.0, u->hp_max); break;
            case 2:
                u->hp_max = sim::Fixed::from_double(std::max(0.0, v));
                if (u->hp > u->hp_max) u->hp = u->hp_max;
                break;
            case 4: case 39: u->energy = clampv(v, u->energy_max); break;
            case 5: u->energy = clampv(u->energy_max.to_double() * v / 100.0, u->energy_max); break;
            case 6: u->energy_max = sim::Fixed::from_double(std::max(0.0, v)); break;
            case 8: case 40: u->shields = clampv(v, u->shields_max); break;
            case 9: u->shields = clampv(u->shields_max.to_double() * v / 100.0, u->shields_max); break;
            case 10: u->shields_max = sim::Fixed::from_double(std::max(0.0, v)); break;
            case 14: u->kills = std::int32_t(v); break;
            case 20: case 41: u->speed = sim::Fixed::from_double(std::max(0.0, v)); break;
            case 22: u->resource_left = std::int32_t(v); break;
            default: break;
        }
        return Value{};
    });
}

void MissionScript::bind_unit_behaviors() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitHasBehavior", [this](NativeCall& c) { return Value::of_bool(behavior_count(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitHasBehavior2", [this](NativeCall& c) { return Value::of_bool(behavior_count(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitBehaviorCount", [this](NativeCall& c) { return Value::of_int(behavior_count(c.i(0), c.s(1))); });
    static const bool kBehApplyOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
    auto beh_ref = [this](const std::string& name) {
        auto it = beh_refs_.find(name);
        if (it == beh_refs_.end()) it = beh_refs_.emplace(name, app::behavior_effect(*cat_, world_, name)).first;
        return it->second;
    };
    auto add_beh = [this, beh_ref](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        const std::string name = c.s(1);
        behavior_count(c.i(0), name) += std::max<int>(1, int(c.i(3)));
        ++wstats_.behaviors_added;
        if (kBehApplyOld || !cat_) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        if (world_.add_script_behavior(id, beh_ref(name))) ++wstats_.behaviors_applied;
        if (app::apply_wander_behavior(*cat_, world_.unit(id), name)) ++wstats_.wanders_started;
        const std::string w = cat_->behavior_weapon_enable(name);
        if (!w.empty() && app::arm_enabled_weapon(*cat_, world_.unit(id), w, world_.unit_refold()) && world_.set_weapon_toggle(id, true, false))
            ++wstats_.weapons_enabled;
        return Value{};
    };
    vm.bind("UnitBehaviorAdd", add_beh);
    vm.bind("UnitBehaviorAddPlayer", add_beh);
    auto remove_beh = [this, beh_ref](NativeCall& c, std::size_t count_arg) {
        const std::string name = c.s(1);
        int& n = behavior_count(c.i(0), name);
        const std::int64_t k = c.i(int(count_arg));
        n = k < 0 ? 0 : std::max<int>(0, n - int(std::max<std::int64_t>(1, k)));
        if (n > 0 || kBehApplyOld || !cat_ || !unit(c.i(0))) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        if (world_.remove_script_behavior(id, beh_ref(name)) > 0) ++wstats_.behaviors_removed;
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
            o->x = p->x;
            o->y = p->y;
        }
        return Value{};
    });
    vm.bind("OrderSetTargetUnit", [this](NativeCall& c) {
        if (OrderObj* o = rt_.vm().as<OrderObj>(c.i(0))) {
            o->kind = 2;
            o->target = c.i(1);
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
            if (!basic && o.type != sim::OrderType::Idle && !mv && !at) unknown = true;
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
            if (!basic) note_unsupported("UnitOrderIsValid " + o->ability + " cost, cooldown and target rules");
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

void MissionScript::bind_actors() {
    script::Vm& vm = rt_.vm();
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
        if (name == "SiteHosted") last_site_ = c.s(2);
        if (u > 0 && name != "SiteHosted")
            deliver(u, name, hosted_model ? "CreateModel " + (last_site_.empty() ? std::string("Ref_Origin") : last_site_) : std::string("Create"));
        return v;
    });
    vm.bind("ActorFrom", [this](NativeCall& c) {
        if (c.s(0) == "::LastCreated" && last_actor_ != 0) {
            ++wstats_.actor_calls;
            return Value::of_handle(last_actor_);
        }
        return new_actor(c.s(0), 0, false, false);
    });
    vm.bind("ActorFromScope", [this](NativeCall& c) {
        const std::string n = c.s(1);
        return new_actor(n, actor_unit(c.i(0)), n == "::Main", false);
    });
    vm.bind("ActorFromActor", [this](NativeCall& c) {
        const std::string n = c.s(1);
        return new_actor(n, actor_unit(c.i(0)), n == "::Main", false);
    });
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
    vm.bind("EventUnitDamageAttempted", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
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

Value MissionScript::send_wave(NativeCall& c) {
    ++waves_sent_;
    const int player = int(c.i(0));
    WaveSetup setup = wave_setup_[player];
    wave_setup_.erase(player);
    const int dd = difficulty_ + 1;
    std::map<std::string, int> need;
    for (const WaveAdd& a : wave_adds_)
        if (a.difficulty == dd && a.count > 0) need[a.type] += a.count;
    wave_adds_.clear();

    Wave w;
    w.player = player;
    w.tick = rt_.vm().now();
    auto usable = [this, player](std::uint32_t i) {
        const sim::Unit& u = world_.units()[i];
        return u.alive && script_player(u.player) == player && !u.hidden && !u.loaded && u.speed.raw() > 0 &&
               !in_wave_.count(unit_handle(i)) && !natives_.script_controlled.count(unit_handle(i));
    };
    for (std::int64_t h : setup.use_units)
        if (h > 0 && std::size_t(h - 1) < world_.units().size() && usable(std::uint32_t(h - 1))) {
            w.units.push_back(h);
            in_wave_.insert(h);
        }
    const bool train = !env_on("OMC_WAVE_TRAIN_OLD") && cat_ && c.i(1) > 0;
    std::map<std::string, int> left;
    for (auto& [type, n] : need) {
        int got = 0;
        for (std::uint32_t i = 0; i < world_.units().size() && got < n; ++i) {
            if (!usable(i)) continue;
            const bool match = (i < types_.size() && types_[i] == type) || world_.units()[i].catalog_id == type;
            if (!match) continue;
            w.units.push_back(unit_handle(i));
            in_wave_.insert(unit_handle(i));
            ++got;
        }
        if (n > got && train) {
            const int queued = train_for_wave(player, type, n - got);
            if (queued > 0) left[type] = queued;
            wstats_.wave_missing += std::size_t(n - got - queued);
            if (n - got - queued > 0) rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(n - got - queued));
        } else {
            wstats_.wave_missing += std::size_t(n - got);
            if (n - got > 0) rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(n - got));
        }
    }

    if (setup.target_kind == 1) {
        w.has_target = true;
        w.tx = setup.tx;
        w.ty = setup.ty;
    } else if (setup.target_kind == 2) {
        if (sim::Unit* t = unit(setup.target_unit); t && t->alive) {
            w.has_target = true;
            w.tx = t->x.to_double();
            w.ty = t->y.to_double();
        }
    } else if (setup.target_kind == 3) {
        auto is_target = [&](int p) {
            if (p <= 0 || p == player || world_.are_allied(world_player(p), world_player(player))) return false;
            if (setup.target_players.empty()) return true;
            return std::find(setup.target_players.begin(), setup.target_players.end(), p) != setup.target_players.end();
        };
        const sim::Unit* pick = nullptr;
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive || u.hidden || !is_target(script_player(u.player))) continue;
            if (u.attributes & sim::kAttrStructure) {
                pick = &u;
                break;
            }
            if (!pick) pick = &u;
        }
        if (pick) {
            w.has_target = true;
            w.tx = pick->x.to_double();
            w.ty = pick->y.to_double();
        }
    }

    std::vector<std::pair<double, double>> legs = setup.waypoints;
    if (w.has_target) legs.push_back({w.tx, w.ty});
    if (!left.empty()) {
        int queued = 0;
        for (const auto& [type, n] : left) queued += n;
        rt_.log("wave", "player " + std::to_string(player) + " gathers " + std::to_string(w.units.size()) + " units, trains " +
                            std::to_string(queued) + " for up to " + std::to_string(c.i(1)) + " s");
        pending_waves_.push_back({std::move(w), std::move(legs), std::move(left),
                                  rt_.vm().now() + c.i(1) * script::Vm::kTicksPerSecond});
    } else {
        rt_.log("wave", "player " + std::to_string(player) + " units " + std::to_string(w.units.size()) +
                            (w.has_target ? " target" : " no target") + " in " + std::to_string(c.i(1)) + " s");
        dispatch_wave(std::move(w), legs);
    }
    if (c.b(2)) c.wait_ticks(std::max<std::int64_t>(1, c.i(1) * script::Vm::kTicksPerSecond));
    return Value::of_int(std::int64_t(waves_sent_));
}

void MissionScript::bind_waves() {
    if (env_on("OMC_ATTACK_WAVE_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("AIAttackWaveAddUnits", [this](NativeCall& c) {
        wave_adds_.push_back({int(c.i(0)), int(c.i(1)), c.s(2)});
        return Value{};
    });
    vm.bind("AIAttackWaveAddWaypoint", [this](NativeCall& c) {
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1)))
            wave_setup_[int(c.i(0))].waypoints.push_back({p->x, p->y});
        return Value{};
    });
    vm.bind("AIAttackWaveClearWaypoints", [this](NativeCall& c) {
        wave_setup_[int(c.i(0))].waypoints.clear();
        return Value{};
    });
    vm.bind("AIAttackWaveSetTargetPoint", [this](NativeCall& c) {
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1))) {
            WaveSetup& s = wave_setup_[int(c.i(0))];
            s.target_kind = 1;
            s.tx = p->x;
            s.ty = p->y;
        }
        return Value{};
    });
    auto target_unit = [this](NativeCall& c) {
        WaveSetup& s = wave_setup_[int(c.i(0))];
        s.target_kind = 2;
        s.target_unit = c.i(1);
        return Value{};
    };
    vm.bind("AIAttackWaveSetTargetUnit", target_unit);
    vm.bind("AIAttackWaveSetTargetUnitPoint", target_unit);
    vm.bind("AIAttackWaveSetTargetUnitGroup", [this](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(1));
        WaveSetup& s = wave_setup_[int(c.i(0))];
        s.target_kind = 2;
        s.target_unit = g && !g->units.empty() ? g->units.front() : 0;
        return Value{};
    });
    vm.bind("AIAttackWaveSetTargetPlayer", [this](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(1));
        WaveSetup& s = wave_setup_[int(c.i(0))];
        s.target_kind = 3;
        s.target_players = g ? g->players : std::vector<int>{};
        return Value{};
    });
    auto melee = [this](NativeCall& c) {
        WaveSetup& s = wave_setup_[int(c.i(0))];
        s.target_kind = 3;
        s.target_players.clear();
        return Value{};
    };
    for (const char* n : {"AIAttackWaveSetTargetMelee", "AIAttackWaveSetTargetMeleeHarass",
                          "AIAttackWaveSetTargetMeleeDefend"})
        vm.bind(n, melee);
    vm.bind("AIAttackWaveUseUnit", [this](NativeCall& c) {
        wave_setup_[int(c.i(0))].use_units.push_back(c.i(1));
        return Value{};
    });
    vm.bind("AIAttackWaveUseGroup", [this](NativeCall& c) {
        if (const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(1)))
            for (std::int64_t h : g->units) wave_setup_[int(c.i(0))].use_units.push_back(h);
        return Value{};
    });
    for (const char* n : {"AIAttackWaveSetGatherPoint", "AIAttackWaveSetKeepAlive", "AIAttackWaveSetGatherEarlyNoReplace",
                          "AIAttackWaveCancel"})
        vm.bind(n, [](NativeCall&) { return Value{}; });

    vm.bind("AIAttackWaveSend", [this](NativeCall& c) { return send_wave(c); });
}

void MissionScript::dispatch_wave(Wave w, const std::vector<std::pair<double, double>>& legs) {
    if (!w.units.empty()) {
        ++wstats_.waves_formed;
        wstats_.wave_units += w.units.size();
    }
    for (std::int64_t h : w.units) {
        bool first = true;
        for (const auto& [x, y] : legs) {
            sim::Order o;
            o.type = sim::OrderType::AttackMove;
            o.tx = sim::Fixed::from_double(x);
            o.ty = sim::Fixed::from_double(y);
            static const bool kWaveTriggerOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
            world_.issue(std::uint32_t(h - 1), o, !first, true, !kWaveTriggerOld);
            first = false;
        }
        if (!legs.empty() && ordered_.size() < 4096) {
            const sim::Unit& u = world_.units()[std::size_t(h - 1)];
            ordered_.push_back({h, u.x.to_double(), u.y.to_double(), rt_.vm().now(), "wave"});
        }
    }
    waves_.push_back(std::move(w));
}

int MissionScript::train_for_wave(int player, const std::string& type, int n) {
    if (!cat_ || n <= 0) return 0;
    const int wp = world_player(player);
    struct Producer {
        std::uint32_t id;
        int minerals, gas;
        double time;
    };
    std::vector<Producer> producers;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!u.alive || u.player != wp || u.constructing || !(u.attributes & sim::kAttrStructure)) continue;
        bool found = false;
        for (const data::Catalog::TrainProduct& p : cat_->unit_train_products(u.catalog_id)) {
            if (p.unit != type) continue;
            const auto row = cat_->ability_info_row(p.ability, p.command);
            producers.push_back({i, row ? row->minerals : 0, row ? row->gas : 0, row && row->time > 0 ? row->time : p.time});
            found = true;
            break;
        }
        static const bool kWaveLarvaOld = env_on("OMC_WAVE_LARVA_OLD");
        if (!found && !kWaveLarvaOld && u.spawner_proto >= 0)
            for (const data::Catalog::TrainProduct& p : cat_->unit_train_products("Larva")) {
                if (p.unit != type) continue;
                const auto row = cat_->ability_info_row(p.ability, p.command);
                producers.push_back({i, row ? row->minerals : 0, row ? row->gas : 0, row && row->time > 0 ? row->time : p.time});
                break;
            }
    }
    if (producers.empty()) return 0;
    auto it = type_protos_.find(type);
    if (it == type_protos_.end()) {
        sim::Unit proto;
        try {
            proto = app::make_unit(*cat_, type, 0);
        } catch (const std::exception&) {
            return 0;
        }
        it = type_protos_.emplace(type, std::move(proto)).first;
    }
    sim::Unit proto = it->second;
    proto.player = wp;
    int queued = 0;
    for (int k = 0; k < n; ++k) {
        const Producer* best = nullptr;
        for (const Producer& p : producers)
            if (!best || world_.queue_count(p.id) < world_.queue_count(best->id)) best = &p;
        if (!best || !world_.queue_train(best->id, proto, best->minerals, best->gas, sim::Fixed::from_double(best->time))) break;
        ++queued;
    }
    wstats_.wave_trained += std::size_t(queued);
    return queued;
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
        ++it;
        if (!u.burrowed || u.hidden || u.loaded || world_.is_burrowing(id)) continue;
        const std::string variant = cat_->burrowed_variant(u.catalog_id);
        if (ac.ability != cat_->unburrow_ability(u.catalog_id) && (variant.empty() || ac.ability != cat_->unburrow_ability(variant)))
            continue;
        const double ux = u.x.to_double(), uy = u.y.to_double();
        bool found = false;
        for (const sim::Unit& o : all) {
            if (!o.alive || o.hidden || o.loaded || o.id == u.id) continue;
            if (script_player(o.player) <= 0 || world_.are_allied(o.player, u.player)) continue;
            if ((o.attributes & ac.req_attr) != ac.req_attr || (o.attributes & ac.exc_attr) != 0) continue;
            const std::uint8_t plane = o.flying ? 2 : 1;
            if ((ac.req_plane != 0 && (ac.req_plane & plane) == 0) || (ac.exc_plane & plane) != 0) continue;
            const double reach = ac.range + u.radius.to_double() + o.radius.to_double();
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

void MissionScript::step_waves() {
    if (pending_waves_.empty()) return;
    if (natives_.ai_time_paused) {
        for (PendingWave& p : pending_waves_) ++p.deadline;
        return;
    }
    const std::int64_t now = rt_.vm().now();
    for (std::size_t k = 0; k < pending_waves_.size();) {
        PendingWave& pw = pending_waves_[k];
        const int player = pw.w.player;
        for (auto& [type, n] : pw.need) {
            for (std::uint32_t i = 0; i < world_.units().size() && n > 0; ++i) {
                const sim::Unit& u = world_.units()[i];
                if (!u.alive || script_player(u.player) != player || u.hidden || u.loaded || u.speed.raw() <= 0 || u.catalog_id != type ||
                    in_wave_.count(unit_handle(i)) || natives_.script_controlled.count(unit_handle(i)))
                    continue;
                pw.w.units.push_back(unit_handle(i));
                in_wave_.insert(unit_handle(i));
                --n;
            }
        }
        int left = 0;
        for (const auto& [type, n] : pw.need) left += n;
        if (left > 0 && now < pw.deadline) {
            ++k;
            continue;
        }
        wstats_.wave_missing += std::size_t(left);
        rt_.log("wave", "player " + std::to_string(player) + " units " + std::to_string(pw.w.units.size()) +
                            (pw.w.has_target ? " target" : " no target") + " after gathering, " + std::to_string(left) + " missing");
        dispatch_wave(std::move(pw.w), pw.legs);
        pending_waves_.erase(pending_waves_.begin() + std::ptrdiff_t(k));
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
            world_.set_restrictions_enabled(world_player(int(c.i(0))), c.b(1));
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

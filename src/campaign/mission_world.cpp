#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

#include "omc/app/spawn.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/weapon.hpp"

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

void MissionScript::bind_world() {
    if (env_on("OMC_SCRIPT_UNIT_NATIVES_OLD")) return;
    script::Vm& vm = rt_.vm();
    bind_cargo();

    vm.bind("UnitCreate", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(4));
        const std::string type = c.s(1);
        const int player = int(c.i(3));
        const double facing = c.argc > 5 ? c.f(5) : 0.0;
        std::vector<std::int64_t> made;
        for (std::int64_t k = 0; k < c.i(0) && k < 500; ++k) {
            const sim::Fixed x = sim::Fixed::from_double(p ? p->x : 0.0);
            const sim::Fixed y = sim::Fixed::from_double(p ? p->y : 0.0);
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

    vm.bind("UnitHasBehavior", [this](NativeCall& c) { return Value::of_bool(behavior_count(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitHasBehavior2", [this](NativeCall& c) { return Value::of_bool(behavior_count(c.i(0), c.s(1)) > 0); });
    vm.bind("UnitBehaviorCount", [this](NativeCall& c) { return Value::of_int(behavior_count(c.i(0), c.s(1))); });
    auto add_beh = [this](NativeCall& c) {
        if (!unit(c.i(0))) return Value{};
        behavior_count(c.i(0), c.s(1)) += std::max<int>(1, int(c.i(3)));
        ++wstats_.behaviors_added;
        return Value{};
    };
    vm.bind("UnitBehaviorAdd", add_beh);
    vm.bind("UnitBehaviorAddPlayer", add_beh);
    vm.bind("UnitBehaviorRemove", [this](NativeCall& c) {
        int& n = behavior_count(c.i(0), c.s(1));
        const std::int64_t k = c.i(2);
        n = k < 0 ? 0 : std::max<int>(0, n - int(std::max<std::int64_t>(1, k)));
        return Value{};
    });

    vm.bind("WorldHeight", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!p || !height_) return Value::of_fixed(0);
        return Value::of_fixed(height_(p->x, p->y));
    });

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

    vm.bind("UnitIssueOrder", [this](NativeCall& c) {
        sim::Unit* su = unit(c.i(0));
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
        if (!su || !su->alive || !o) return Value::of_bool(false);
        const std::string a = lower(o->ability);
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        const int queue = int(c.i(2));
        double tx = o->x, ty = o->y;
        if (o->kind == 3) {
            tx += su->x.to_double();
            ty += su->y.to_double();
        }
        sim::Unit* tu = o->kind == 2 ? unit(o->target) : nullptr;
        if (o->kind == 2 && (!tu || !tu->alive)) return Value::of_bool(false);
        sim::Order so;
        bool mapped = true;
        if (a == "stop") {
            world_.stop(id);
            ++wstats_.orders_issued;
            return Value::of_bool(true);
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
        if (!mapped || (o->kind == 0 && so.type != sim::OrderType::HoldPosition && so.type != sim::OrderType::Unload)) {
            ++wstats_.orders_unmapped;
            rt_.log("order_unmapped", o->ability + "," + std::to_string(o->cmd));
            return Value::of_bool(false);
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
        if (so.type == sim::OrderType::Patrol) {
            so.px = su->x;
            so.py = su->y;
        }
        bool ok = false;
        if (queue == 2) {
            su->orders.insert(su->orders.begin(), so);
            ok = true;
        } else {
            ok = world_.issue(id, so, queue == 1);
        }
        if (ok) {
            ++wstats_.orders_issued;
            if (ordered_.size() < 4096)
                ordered_.push_back({c.i(0), su->x.to_double(), su->y.to_double(), rt_.vm().now(),
                                    o->ability + "," + std::to_string(o->cmd)});
        }
        return Value::of_bool(ok);
    });
    vm.bind("UnitOrderCount", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        return Value::of_int(u ? std::int64_t(u->orders.size()) : 0);
    });
    vm.bind("UnitOrderHasAbil", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value::of_bool(false);
        const std::string a = lower(c.s(1));
        for (const sim::Order& o : u->orders) {
            const bool mv = o.type == sim::OrderType::Move || o.type == sim::OrderType::Patrol ||
                            o.type == sim::OrderType::HoldPosition;
            const bool at = o.type == sim::OrderType::Attack || o.type == sim::OrderType::AttackMove;
            if ((a == "move" && mv) || (a == "attack" && at)) return Value::of_bool(true);
        }
        return Value::of_bool(false);
    });
    vm.bind("UnitOrderIsValid", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
        if (!o || !unit(c.i(0))) return Value::of_bool(false);
        const std::string a = lower(o->ability);
        return Value::of_bool(a == "move" || a == "attack" || a == "stop");
    });

    auto actor = [this](const std::string& name) {
        ++wstats_.actor_calls;
        auto o = std::make_unique<ActorObj>();
        o->name = name;
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    };
    vm.bind("ActorCreate", [actor](NativeCall& c) { return actor(c.s(1)); });
    vm.bind("ActorFrom", [actor](NativeCall& c) { return actor(c.s(0)); });
    vm.bind("ActorFromScope", [actor](NativeCall& c) { return actor(c.s(1)); });
    vm.bind("ActorFromActor", [actor](NativeCall& c) { return actor(c.s(1)); });
    vm.bind("ActorScopeFromUnit", [actor](NativeCall& c) { return actor("unit#" + std::to_string(c.i(0))); });
    vm.bind("ActorScopeFrom", [actor](NativeCall& c) { return actor(c.s(0)); });
    auto send = [this](const std::string& msg) {
        ++wstats_.actor_calls;
        const std::size_t sp = msg.find(' ');
        ++actor_msgs_[msg.substr(0, sp)];
        return Value{};
    };
    vm.bind("ActorSend", [send](NativeCall& c) { return send(c.s(1)); });
    vm.bind("ActorSendTo", [send](NativeCall& c) { return send(c.s(2)); });
    vm.bind("ActorScopeSend", [send](NativeCall& c) { return send(c.s(1)); });

    vm.bind("EventUnitRegion", [](NativeCall& c) { return Value::of_handle(c.th.ev.region); });
    vm.bind("EventUnitTarget", [](NativeCall& c) { return Value::of_handle(c.th.ev.target); });
    vm.bind("EventUnitTargetUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.target); });
    vm.bind("EventUnitOrder", [](NativeCall& c) { return Value::of_handle(c.th.ev.order); });
    vm.bind("EventUnitDamageAmount", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
    vm.bind("EventUnitDamageAttempted", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
    vm.bind("EventUnitDamageSourceUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.other_unit); });
    vm.bind("EventUnitDamageSourcePlayer", [](NativeCall& c) { return Value::of_int(c.th.ev.source_player); });
    vm.bind("EventUnitTargetPoint", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        return Value::of_handle(rt_.make_point(o ? o->x : 0.0, o ? o->y : 0.0));
    });

    bind_waves();
    bind_revealers();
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

    vm.bind("AIAttackWaveSend", [this](NativeCall& c) {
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
                   !in_wave_.count(unit_handle(i));
        };
        for (std::int64_t h : setup.use_units)
            if (h > 0 && std::size_t(h - 1) < world_.units().size() && usable(std::uint32_t(h - 1))) {
                w.units.push_back(h);
                in_wave_.insert(h);
            }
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
            wstats_.wave_missing += std::size_t(n - got);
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
                world_.issue(std::uint32_t(h - 1), o, !first);
                first = false;
            }
            if (!legs.empty() && ordered_.size() < 4096) {
                const sim::Unit& u = world_.units()[std::size_t(h - 1)];
                ordered_.push_back({h, u.x.to_double(), u.y.to_double(), rt_.vm().now(), "wave"});
            }
        }
        waves_.push_back(w);
        rt_.log("wave", "player " + std::to_string(player) + " units " + std::to_string(w.units.size()) +
                            (w.has_target ? " target" : " no target") + " in " + std::to_string(c.i(1)) + " s");
        if (c.b(2)) c.wait_ticks(std::max<std::int64_t>(1, c.i(1) * script::Vm::kTicksPerSecond));
        return Value::of_int(std::int64_t(waves_sent_));
    });
}

void MissionScript::bind_revealers() {
    if (env_on("OMC_SCRIPT_REVEALER_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("VisRevealerCreate", [this](NativeCall& c) {
        Revealer r{int(c.i(0)), c.i(1), true, false};
        const RegionObj* o = rt_.vm().as<RegionObj>(c.i(1));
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
        return Value::of_int(std::int64_t(revealers_.size()));
    });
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
}

}

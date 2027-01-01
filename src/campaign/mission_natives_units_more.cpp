#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr std::uint32_t order_bit(sim::OrderType t) { return 1u << unsigned(t); }

std::uint32_t orders_of(const std::string& kind) {
    using sim::OrderType;
    if (kind == "CAbilMove") return order_bit(OrderType::Move) | order_bit(OrderType::Patrol) | order_bit(OrderType::HoldPosition);
    if (kind == "CAbilAttack") return order_bit(OrderType::Attack) | order_bit(OrderType::AttackMove);
    if (kind == "CAbilStop") return order_bit(OrderType::Idle);
    if (kind == "CAbilHarvest") return order_bit(OrderType::Gather);
    if (kind == "CAbilRepair") return order_bit(OrderType::Repair);
    if (kind == "CAbilTransport") return order_bit(OrderType::Unload);
    return 0;
}

}

double MissionScript::height_of(std::int64_t handle) {
    const auto it = room_.heights.find(handle);
    if (it != room_.heights.end()) return it->second.at(double(rt_.vm().now()));
    const sim::Unit* u = unit(handle);
    return u ? u->fly_height.to_double() : 0.0;
}

void MissionScript::set_height(std::int64_t handle, double height, double seconds) {
    ScriptHeight h;
    h.from = height_of(handle);
    h.to = height;
    h.start_tick = rt_.vm().now();
    h.ticks = room_ticks(seconds);
    room_.heights[handle] = h;
}

void MissionScript::bind_height_natives() {
    bind_room("UnitSetHeight", [this](NativeCall& c) {
        if (unit(c.i(0))) set_height(c.i(0), c.f(1), c.f(2));
        return Value{};
    });
    bind_room("UnitForceStatusBar", [this](NativeCall& c) {
        if (!unit(c.i(0))) return Value{};
        if (c.b(1)) room_.forced_bars.insert(c.i(0));
        else room_.forced_bars.erase(c.i(0));
        return Value{};
    });
    const auto set_duration = [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        const std::string name = c.s(1);
        const double seconds = c.f(2);
        if (!u || seconds <= 0.0) return Value{};
        bool held = false;
        for (sim::BehaviorInstance& b : u->behaviors) {
            if (b.src != app::behavior_id_hash(name)) continue;
            b.permanent = false;
            b.timer = sim::Fixed::from_double(seconds);
            held = true;
        }
        if (!held || !cat_ || !cat_->find("CBehavior", name)) return Value{};
        for (const core::XmlNode& n : cat_->resolved("CBehavior", name))
            if (n.name == "DisplayDuration" && n.attr_or("value", "0") == "1") room_.bars[c.i(0)] = ScriptBar{name, rt_.vm().now(), room_ticks(seconds)};
        return Value{};
    };
    bind_room("UnitBehaviorSetDuration", set_duration);
    bind_room("UnitBehaviorSetDurationRemaining", set_duration);
}

static int magazine_held(const sim::World& world, std::uint32_t id, const std::string& ammo) {
    return int(std::count_if(world.units().begin(), world.units().end(), [&](const sim::Unit& u) {
        return u.alive && u.magazine_ammo && u.loaded && u.transport_id == id && u.catalog_id == ammo;
    }));
}

void MissionScript::bind_more_unit_natives() {
    bind_height_natives();
    bind_room("UnitMoverExists", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        static const bool plane_old = native_switch("OMC_SCRIPT_MOVER_PLANE_OLD");
        return Value::of_bool(u && u->alive && (c.s(1) == "Fly") == (u->flying || (u->glides && !plane_old)));
    });
    bind_room("UnitTestPlane", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        const Value* air = rt_.vm().global("c_planeAir");
        return Value::of_bool(u && u->alive && (c.i(1) == (air ? air->i : 1)) == u->flying);
    });
    bind_room("OrderTargetingUnitGroup", [this](NativeCall& c) {
        auto o = std::make_unique<OrderObj>();
        if (const auto* a = rt_.vm().as<script::AbilCmdObj>(c.i(0))) {
            o->ability = a->ability;
            o->cmd = a->index;
        }
        o->kind = 2;
        if (const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(1)))
            for (std::int64_t h : g->units)
                if (const sim::Unit* u = unit(h); u && u->alive) {
                    if (o->target == 0) o->target = h;
                    if (native_switch("OMC_GROUP_TARGET_ORDER_OLD")) break;
                    o->targets.push_back(h);
                }
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    });
    bind_room("RegionPlayableMapSet", [this](NativeCall& c) {
        const auto* r = rt_.vm().as<RegionObj>(c.i(0));
        if (!r) return Value{};
        CameraBounds b;
        const bool some = !r->entire_map && r->region.bounds(b.x0, b.y0, b.x1, b.y1);
        if (!some && !r->entire_map) return Value{};
        b.minimap = true;
        for (int p = 1; p < 16; ++p) {
            if (some) natives_.camera_bounds[p] = b;
            else natives_.camera_bounds.erase(p);
        }
        return Value{};
    });
    bind_room("CreepSetSpeed", [this](NativeCall& c) {
        if (c.i(0) == 0 || c.i(0) == 1) world_.creep().set_speed(c.i(0) == 0, int(std::clamp(c.f(1), 0.0, 10000.0)));
        return Value{};
    });
    bind_room("UnitMagazineArm", [this](NativeCall& c) {
        const sim::Unit* silo = unit(c.i(0));
        const auto* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        if (!silo || !silo->alive || !a || !cat_) return Value{};
        static const bool kind_old = native_switch("OMC_SCRIPT_MAGAZINE_KIND_OLD");
        if (kind_old ? world_.hangar_stock(std::uint32_t(c.i(0) - 1)) > 0 || a->ability.find("Hangar") != std::string::npos
                     : world_.hosts_interceptors(std::uint32_t(c.i(0) - 1)) && !cat_->calldown_magazine(a->ability)) {
            world_.hangar_fill(std::uint32_t(c.i(0) - 1), std::int32_t(std::clamp<std::int64_t>(c.i(2), 0, 64)));
            return Value{};
        }
        const auto row = cat_->ability_info_row(a->ability, "Ammo" + std::to_string(a->index + 1));
        if (!row || row->unit.empty() || !cat_->calldown_ammo_unit(row->unit)) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        const int held = magazine_held(world_, id, row->unit);
        sim::Unit ammo = app::make_unit(*cat_, row->unit, silo->player);
        ammo.x = silo->x;
        ammo.y = silo->y;
        ammo.alive = true;
        ammo.loaded = true;
        ammo.transport_id = id;
        static const bool kFillsOld = native_switch("OMC_MAGAZINE_ARM_OLD");
        const std::int64_t most = std::min<std::int64_t>(kFillsOld || rt_.vm().first_run_version() ? c.i(2) : held + std::max<std::int64_t>(c.i(2), 0), 16);
        for (std::int64_t n = held; n < most; ++n) world_.add_unit(ammo);
        return Value{};
    });
    bind_room("UnitMagazineCount", [this](NativeCall& c) {
        const sim::Unit* silo = unit(c.i(0));
        const auto* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        if (!silo || !silo->alive || !a || !cat_) return Value::of_int(0);
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        if (!cat_->calldown_magazine(a->ability)) return Value::of_int(world_.hangar_stock(id));
        const auto row = cat_->ability_info_row(a->ability, "Ammo" + std::to_string(a->index + 1));
        return Value::of_int(row ? magazine_held(world_, id, row->unit) : 0);
    });
    bind_room("UnitCargoValue", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        if (!u || !u->alive) return Value::of_int(0);
        const std::uint32_t id = std::uint32_t(c.i(0) - 1);
        switch (c.i(1)) {
            case 0: return Value::of_int(std::int64_t(world_.passengers(id).size()));
            case 1: return Value::of_int(u->cargo_space);
            case 2: return Value::of_int(world_.cargo_used(id));
            case 3: return Value::of_int(u->cargo_space - world_.cargo_used(id));
            case 4: return Value::of_int(u->cargo_size);
            case 5: return Value::of_int(u->max_cargo_size);
            case 6: {
                if (!u->loaded || u->transport_id == sim::kNoTarget) return Value::of_int(0);
                const std::vector<std::uint32_t> all = world_.passengers(u->transport_id);
                for (std::size_t k = 0; k < all.size(); ++k)
                    if (all[k] == id) return Value::of_int(std::int64_t(k) + 1);
                return Value::of_int(0);
            }
            default: return Value::of_int(0);
        }
    });
    bind_room("UnitGroupClosestToPoint", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        const auto* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!g || !p) return Value{};
        const sim::Fixed x = sim::Fixed::from_double(p->x), y = sim::Fixed::from_double(p->y);
        std::int64_t best = 0;
        std::int64_t least = 0;
        for (std::int64_t h : g->units) {
            const sim::Unit* u = unit(h);
            if (!u || !u->alive) continue;
            const std::int64_t dx = (u->x - x).raw(), dy = (u->y - y).raw(), d = dx * dx + dy * dy;
            if (best && d >= least) continue;
            best = h;
            least = d;
        }
        return Value::of_handle(best);
    });
    bind_room("UnitFilterSetState", [this](NativeCall& c) {
        auto* f = rt_.vm().as<UnitFilterObj>(c.i(0));
        const std::int64_t attribute = c.i(1), state = c.i(2);
        if (!f || attribute < 0 || attribute >= 62 || state < 0 || state > 2) return Value{};
        const std::size_t word = std::size_t(attribute / 32);
        const std::uint32_t bit = 1u << unsigned(attribute % 32);
        f->req[word] &= ~bit;
        f->exc[word] &= ~bit;
        if (state == 1) f->req[word] |= bit;
        if (state == 2) f->exc[word] |= bit;
        return Value{};
    });
    bind_room("UnitAbilityEnable", [this](NativeCall& c) {
        const std::string ability = c.s(1);
        if (!unit(c.i(0)) || ability.empty()) return Value{};
        const data::Catalog::Entry* e = cat_ ? cat_->find("CAbil", ability) : nullptr;
        const std::uint32_t tag = app::behavior_id_hash(ability);
        std::uint32_t orders = e ? orders_of(e->tag) : 0;
        if (const std::vector<std::uint32_t>& off = unit(c.i(0))->abils_off; c.b(2) && orders && !off.empty())
            for (const std::string& id : cat_->ids("CAbil")) {
                const std::uint32_t other = app::behavior_id_hash(id);
                if (other == tag || !std::binary_search(off.begin(), off.end(), other)) continue;
                if (const data::Catalog::Entry* o = cat_->find("CAbil", id)) orders &= ~orders_of(o->tag);
            }
        sim::ScriptAccess::set_ability_enabled(world_, std::uint32_t(c.i(0) - 1), tag, orders, c.b(2));
        return Value{};
    });
}

}

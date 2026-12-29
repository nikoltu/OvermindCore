#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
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

void MissionScript::bind_more_unit_natives() {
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

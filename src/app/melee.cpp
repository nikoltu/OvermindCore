#include "omc/app/melee.hpp"

#include <algorithm>
#include <cstdlib>

#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

namespace {

Fixed step_toward(Fixed from, Fixed to, int amount) {
    if (to > from) return Fixed::from_int(amount);
    if (to < from) return Fixed::from_int(-amount);
    return Fixed();
}

struct Placing {
    sim::World& w;
    MeleeLayout& layout;

    uint32_t add(Unit u, const char* type) {
        uint32_t id = w.add_unit(std::move(u));
        if (layout.unit_type.size() <= id) layout.unit_type.resize(id + 1);
        layout.unit_type[id] = type;
        return id;
    }

    void face(uint32_t id, float yaw) {
        if (layout.unit_facing.size() <= id) {
            layout.unit_facing.resize(id + 1, 0.0f);
            layout.unit_facing_set.resize(id + 1, 0);
        }
        layout.unit_facing[id] = yaw;
        layout.unit_facing_set[id] = 1;
    }
};

bool hostile(const MeleeSetup& s, size_t a, size_t b) {
    return a != b && (s.players[a].team < 0 || s.players[a].team != s.players[b].team);
}

size_t nearest_enemy(const MeleeSetup& s, size_t p) {
    const size_t nplayers = s.players.size();
    const MeleePlayerSetup& ps = s.players[p];
    size_t enemy_ix = (p + 1) % nplayers;
    if (nplayers > 2) {
        std::int64_t best = -1;
        for (size_t q = 0; q < nplayers; ++q) {
            if (!hostile(s, p, q)) continue;
            const std::int64_t dx = std::int64_t(s.players[q].start.x.raw()) - ps.start.x.raw();
            const std::int64_t dy = std::int64_t(s.players[q].start.y.raw()) - ps.start.y.raw();
            const std::int64_t d2 = dx * dx + dy * dy;
            if (best < 0 || d2 < best) {
                best = d2;
                enemy_ix = q;
            }
        }
    }
    return enemy_ix;
}

struct BuildDraw {
    std::uint64_t h;
    const int enemy_race;

    std::uint64_t roll(std::uint64_t mod) {
        h ^= h >> 29;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 32;
        return mod ? h % mod : 0;
    }

    int weight_of(const ai::hd::Pick& pk) const {
        return enemy_race == 1 ? pk.w_protoss : enemy_race == 2 ? pk.w_zerg : pk.w_terran;
    }

    const char* pick_from(const std::vector<ai::hd::Menu>& menus, const std::string& style) {
        const ai::hd::Menu* menu = nullptr;
        for (const ai::hd::Menu& m : menus)
            if (m.style == style) { menu = &m; break; }
        if (!menu || menu->picks.empty()) return nullptr;
        int total = 0;
        for (const ai::hd::Pick& pk : menu->picks) total += weight_of(pk);
        if (total <= 0) return menu->picks[0].build.c_str();
        int r = int(roll(std::uint64_t(total)));
        for (const ai::hd::Pick& pk : menu->picks) {
            r -= weight_of(pk);
            if (r < 0) return pk.build.c_str();
        }
        return menu->picks.back().build.c_str();
    }
};

const MeleePlayerSetup::HdBuildSteps* build_named(const std::vector<MeleePlayerSetup::HdBuildSteps>& v, const char* id) {
    if (!id) return nullptr;
    for (const auto& b : v)
        if (b.id == id) return &b;
    return nullptr;
}

struct Seat : Placing {
    const MeleeSetup& s;
    const size_t p;
    const MeleePlayerSetup& ps;
    const MeleePlayerSetup& enemy;
    MeleePlayerLayout out;
    std::int64_t mcx = 0, mcy = 0;
    const std::size_t ring;
    const bool authored_ring;

    Seat(const Placing& placing, const MeleeSetup& setup, size_t seat)
        : Placing(placing), s(setup), p(seat), ps(s.players[p]), enemy(s.players[nearest_enemy(s, p)]),
          ring(ps.worker_offsets.size()), authored_ring(ring > 0 && std::size_t(ps.worker_count) <= ring) {
              out.config.match_players = int(s.players.size());
          }

    void place_hall() {
        Unit hall = ps.town_hall;
        hall.player = int32_t(p);
        hall.x = ps.start.x;
        hall.y = ps.start.y;
        hall.speed = Fixed();
        out.town_hall = add(std::move(hall), "CommandCenter");
        face(out.town_hall, ps.town_hall_facing);
    }

    void place_resources() {
        for (std::size_t i = 0; i < ps.mineral_positions.size(); ++i) {
            const MeleePos& mp = ps.mineral_positions[i];
            Unit field = i < ps.mineral_protos.size() ? ps.mineral_protos[i] : ps.mineral_field;
            field.player = -1;
            field.x = mp.x;
            field.y = mp.y;
            field.speed = Fixed();
            const uint32_t id = add(std::move(field), "MineralField");
            face(id, kUnauthoredFacing);
            out.minerals.push_back(id);
        }

        for (std::size_t i = 0; i < ps.geyser_positions.size(); ++i) {
            const MeleePos& gp = ps.geyser_positions[i];
            Unit gy = i < ps.geyser_protos.size() ? ps.geyser_protos[i] : ps.geyser_field;
            gy.player = -1;
            gy.x = gp.x;
            gy.y = gp.y;
            gy.speed = Fixed();
            const uint32_t id = add(std::move(gy), "VespeneGeyser");
            face(id, kUnauthoredFacing);
            out.geysers.push_back(id);
        }
    }

    void find_mineral_centre() {
        for (const MeleePos& mp : ps.mineral_positions) {
            mcx += mp.x.raw();
            mcy += mp.y.raw();
        }
        const std::int64_t n_min = std::int64_t(ps.mineral_positions.size());
        if (n_min > 0) {
            mcx /= n_min;
            mcy /= n_min;
        } else {
            mcx = ps.start.x.raw();
            mcy = ps.start.y.raw();
        }
    }

    std::int64_t dist2_to_minerals(const std::pair<int, int>& off) const {
        const std::int64_t dx = std::int64_t(ps.start.x.raw()) + std::int64_t(off.first) * Fixed::kOne - mcx;
        const std::int64_t dy = std::int64_t(ps.start.y.raw()) + std::int64_t(off.second) * Fixed::kOne - mcy;
        return (dx >> 6) * (dx >> 6) + (dy >> 6) * (dy >> 6);
    }

    std::size_t ring_start() const {
        std::size_t window = 0;
        if (authored_ring) {
            std::int64_t best = -1;
            for (std::size_t k = 0; k < ring; ++k) {
                std::int64_t sum = 0;
                for (int i = 0; i < ps.worker_count; ++i) sum += dist2_to_minerals(ps.worker_offsets[(k + std::size_t(i)) % ring]);
                if (best < 0 || sum < best) {
                    best = sum;
                    window = k;
                }
            }
        }
        return window;
    }

    void send_to_node(Unit&& scv, uint32_t node) {
        uint32_t id = add(std::move(scv), "SCV");
        w.unit(id).home_depot = out.town_hall;
        w.unit(id).gather_target = node;
        if (node != sim::kNoTarget)
            w.issue(id, sim::Order{sim::OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
        out.workers.push_back(id);
    }

    void place_workers() {
        const Fixed hall_r = ps.town_hall.radius;
        const std::size_t window = ring_start();
        for (int i = 0; i < ps.worker_count; ++i) {
            Unit scv = ps.worker;
            scv.player = int32_t(p);
            const uint32_t node = out.minerals.empty()
                ? sim::kNoTarget
                : out.minerals[std::size_t(i) % out.minerals.size()];
            Fixed dx, dy;
            if (!ps.mineral_positions.empty()) {
                const MeleePos& mp = ps.mineral_positions[std::size_t(i) % ps.mineral_positions.size()];
                dx = mp.x - ps.start.x;
                dy = mp.y - ps.start.y;
            }
            const Fixed d = sim::isqrt(dx * dx + dy * dy);
            const Fixed off = hall_r + Fixed::from_ratio(3, 4);
            const Fixed sx = Fixed::from_ratio(i % 3, 2) - Fixed::from_ratio(1, 2);
            const Fixed sy = Fixed::from_ratio((i / 3) % 3, 2) - Fixed::from_ratio(1, 2);
            if (authored_ring) {
                const std::pair<int, int>& o = ps.worker_offsets[(window + std::size_t(i)) % ring];
                scv.x = ps.start.x + Fixed::from_int(o.first);
                scv.y = ps.start.y + Fixed::from_int(o.second);
            } else if (d.raw() > 0) {
                scv.x = ps.start.x + dx * off / d + sx;
                scv.y = ps.start.y + dy * off / d + sy;
            } else {
                scv.x = ps.start.x + sx;
                scv.y = ps.start.y + off + sy;
            }
            send_to_node(std::move(scv), node);
        }
    }

    void place_extras() {
        for (const MeleePlayerSetup::StartExtra& ex : ps.start_extras) {
            std::vector<std::size_t> order;
            for (std::size_t k = 0; k < ex.offsets.size(); ++k) order.push_back(k);
            std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                return dist2_to_minerals(ex.offsets[a]) > dist2_to_minerals(ex.offsets[b]);
            });
            for (int c = 0; c < ex.count; ++c) {
                Unit extra = ex.proto;
                extra.player = int32_t(p);
                extra.alive = true;
                if (!order.empty()) {
                    const std::pair<int, int>& o = ex.offsets[order[std::size_t(c) % order.size()]];
                    extra.x = ps.start.x + Fixed::from_int(o.first);
                    extra.y = ps.start.y + Fixed::from_int(o.second);
                } else {
                    extra.x = ps.start.x;
                    extra.y = ps.start.y;
                }
                add(std::move(extra), ex.type.c_str());
            }
        }
    }

    void place_gas_workers() {
        const Fixed hall_r = ps.town_hall.radius;
        const uint32_t geyser = out.geysers.front();
        const MeleePos& gpos = ps.geyser_positions.front();
        Fixed dx = gpos.x - ps.start.x, dy = gpos.y - ps.start.y;
        const Fixed d = sim::isqrt(dx * dx + dy * dy);
        const Fixed off = hall_r + Fixed::from_ratio(3, 4);
        for (int i = 0; i < ps.gas_worker_count; ++i) {
            Unit scv = ps.worker;
            scv.player = int32_t(p);
            scv.gathers_gas = true;
            const Fixed sx = Fixed::from_ratio(i % 3, 2) - Fixed::from_ratio(1, 2);
            if (d.raw() > 0) {
                scv.x = ps.start.x + dx * off / d + sx;
                scv.y = ps.start.y + dy * off / d;
            } else {
                scv.x = ps.start.x + sx;
                scv.y = ps.start.y - off;
            }
            send_to_node(std::move(scv), geyser);
        }
    }

    void plan_buildings() {
        out.barracks = sim::kNoTarget;
        Unit prod_proto = ps.producer;
        prod_proto.speed = Fixed();
        out.config.producer_unit =
            ai::BuildItem{prod_proto, ps.producer_mineral_cost, ps.producer_gas_cost,
                          ps.producer_build_time, false};
        out.config.has_producer = true;
        if (ps.supply_unit.supply_provides.raw() > 0 && !std::getenv("OMC_AI_NO_SUPPLY")) {
            out.config.supply_unit = ai::BuildItem{ps.supply_unit, ps.supply_mineral_cost, 0, ps.supply_build_time, false};
            out.config.has_supply = true;
        }
        if (!s.expansion_sites.empty()) {
            Unit hall_proto = ps.town_hall;
            hall_proto.speed = Fixed();
            out.config.has_expansion = true;
            out.config.expansion_unit = ai::BuildItem{hall_proto, ps.town_hall_mineral_cost, 0, ps.town_hall_build_time, false};
            for (const MeleePos& e : s.expansion_sites) out.config.expansion_sites.push_back({e.x, e.y});
        }

        if (ps.has_tech) {
            Unit tech_proto = ps.tech_unit;
            tech_proto.speed = Fixed();
            out.config.build_order.push_back(
                ai::BuildItem{tech_proto, ps.tech_mineral_cost, ps.tech_gas_cost,
                              ps.tech_build_time, false});
        }
    }

    void plan_army() {
        out.config.army_unit =
            ai::BuildItem{ps.army_unit, ps.army_mineral_cost, ps.army_gas_cost,
                          ps.army_build_time, true, ps.army_count};
        if (ps.has_army_unit2) {
            out.config.army_unit2 =
                ai::BuildItem{ps.army_unit2, ps.army2_mineral_cost, ps.army2_gas_cost,
                              ps.army2_build_time, true};
            out.config.has_army_unit2 = true;
            out.config.army_unit2_gate = ps.army_unit2_gate;
            out.config.tech_chain = ps.tech_chain;
        }
        out.config.army_threshold = ps.army_threshold;
        for (const auto& ph : ps.wave_phases)
            out.config.wave_phases.push_back(ai::MeleeConfig::WavePhase{ph.first, ph.second});
        for (std::size_t t = 0; t < ps.wave_ladders.size(); ++t)
            for (const auto& ph : ps.wave_ladders[t])
                out.config.wave_ladders[t].push_back(ai::MeleeConfig::WavePhase{ph.first, ph.second});
        out.config.stock = ps.stock;
    }

    void plan_build() {
        BuildDraw draw{w.seed() * 0x9E3779B97F4A7C15ull + (std::uint64_t(p) + 1) * 0xD1B54A32D192ED03ull, enemy.race_index};
        const std::string style = ps.hd_open_menus[draw.roll(std::uint64_t(ps.hd_open_menus.size()))].style;
        const char* open_id = draw.pick_from(ps.hd_open_menus, style);
        const char* mid_id = draw.pick_from(ps.hd_mid_menus, style);
        const MeleePlayerSetup::HdBuildSteps* open = build_named(ps.hd_openings, open_id);
        const MeleePlayerSetup::HdBuildSteps* mid = build_named(ps.hd_mids, mid_id);
        const MeleePlayerSetup::HdBuildSteps* late = nullptr;
        if (!ps.hd_late_menus.empty()) {
            const std::string lstyle = ps.hd_late_menus[draw.roll(std::uint64_t(ps.hd_late_menus.size()))].style;
            late = build_named(ps.hd_lates, draw.pick_from(ps.hd_late_menus, lstyle));
        }
        if (open) {
            out.config.hd_stock = open->stock;
            out.config.hd_build_id = open->id;
            if (mid) {
                out.config.hd_stock.insert(out.config.hd_stock.end(), mid->stock.begin(), mid->stock.end());
                out.config.hd_build_id += " + " + mid->id;
            }
            if (late) {
                out.config.hd_stock.insert(out.config.hd_stock.end(), late->stock.begin(), late->stock.end());
                out.config.hd_build_id += " + " + late->id;
            }
        }
    }

    void plan_workers() {
        Unit wproto = ps.worker;
        wproto.is_worker = true;
        out.config.worker_unit = ai::BuildItem{wproto, ps.worker_mineral_cost, 0,
                                               ps.worker_build_time, false};
        out.config.worker_builds = true;
        out.config.worker_target =
            int(ps.mineral_positions.size()) * 2 + ps.gas_worker_count +
            int(ps.geyser_positions.size()) * out.config.gas_peons_per_geyser;
    }

    void set_goals() {
        out.config.rally_x = ps.start.x + step_toward(ps.start.x, enemy.start.x, 10);
        out.config.rally_y = ps.start.y + step_toward(ps.start.y, enemy.start.y, 10);
        out.config.enemy_x = enemy.start.x;
        out.config.enemy_y = enemy.start.y;
        out.base.producer = out.barracks;
        out.base.depot = out.town_hall;
        out.base.mineral = out.minerals.empty() ? sim::kNoTarget : out.minerals.front();
        out.base.workers = out.workers;
    }
};

void set_variations(const sim::World& w, const MeleeSetup& s, MeleeLayout& layout) {
    layout.unit_variation.assign(w.units().size(), -1);
    for (const Unit& u : w.units()) {
        if (u.catalog_id.empty() || u.id >= layout.unit_variation.size()) continue;
        const double ux = u.x.to_double(), uy = u.y.to_double();
        for (const MeleeSetup::PlacedVariation& pv : s.placed_variations) {
            const double dx = pv.x - ux, dy = pv.y - uy;
            if (dx * dx + dy * dy > 0.01 || pv.type != u.catalog_id) continue;
            layout.unit_variation[u.id] = pv.variation;
            break;
        }
    }
}

}

bool seat_team_slots(const std::vector<MeleeSlot>& slots, std::array<int, 16>& out) {
    out.fill(-1);
    bool any = false;
    for (std::size_t i = 0; i < slots.size() && i < out.size(); ++i) {
        if (slots[i].colour < 0) continue;
        out[i] = slots[i].colour + 1;
        any = true;
    }
    return any;
}

std::vector<int> seat_colours(const std::vector<int>& picked, int count) {
    std::vector<int> out(picked.size(), -1);
    std::vector<bool> used(std::size_t(std::max(count, int(picked.size()))), false);
    const auto take = [&](std::size_t seat, int colour) {
        if (colour < 0 || colour >= int(used.size()) || used[std::size_t(colour)]) return false;
        used[std::size_t(colour)] = true;
        out[seat] = colour;
        return true;
    };
    for (std::size_t i = 0; i < picked.size(); ++i)
        if (picked[i] >= 0) take(i, picked[i]);
    for (std::size_t i = 0; i < picked.size(); ++i) {
        if (out[i] >= 0 || take(i, int(i))) continue;
        for (int c = 0; c < int(used.size()); ++c)
            if (take(i, c)) break;
    }
    return out;
}

MeleeLayout build_melee(sim::World& w, const MeleeSetup& s) {
    MeleeLayout layout;
    const size_t nplayers = s.players.size();

    Placing placing{w, layout};
    for (size_t p = 0; p < nplayers; ++p)
        if (s.players[p].team >= 0) w.player(int32_t(p)).team = s.players[p].team;
    for (size_t p = 0; p < nplayers; ++p) {
        Seat seat(placing, s, p);
        if (!seat.ps.no_town_hall) seat.place_hall();
        seat.place_resources();
        seat.find_mineral_centre();
        seat.place_workers();
        seat.place_extras();
        if (seat.ps.gas_worker_count > 0 && !seat.out.geysers.empty() && !seat.ps.geyser_positions.empty()) seat.place_gas_workers();
        seat.plan_buildings();
        w.player(int32_t(p)).minerals = seat.ps.start_minerals;
        seat.plan_army();
        if (!seat.ps.hd_openings.empty() && !seat.ps.hd_open_menus.empty()) seat.plan_build();
        seat.plan_workers();
        seat.set_goals();
        layout.players.push_back(std::move(seat.out));
    }

    for (std::size_t i = 0; i < s.neutrals.size(); ++i) {
        const uint32_t id = placing.add(s.neutrals[i], s.neutrals[i].catalog_id.c_str());
        if (i < s.neutral_facing.size()) placing.face(id, s.neutral_facing[i]);
    }

    if (layout.unit_type.size() < w.units().size())
        layout.unit_type.resize(w.units().size());
    if (!s.placed_variations.empty()) set_variations(w, s, layout);
    return layout;
}

}

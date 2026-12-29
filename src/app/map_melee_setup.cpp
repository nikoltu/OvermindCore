#include "omc/app/map_melee_setup.hpp"

#include <string>
#include <vector>

#include "omc/data/catalog.hpp"

namespace omc::app {

MeleeSetup melee_setup_for_map(const formats::LoadedMap& map, int worker_count,
                               int patches) {
    using sim::Fixed;
    MapMeleeStarts st = map_melee_starts(map);

    MeleeProtos pr;
    pr.hall.hp = pr.hall.hp_max = Fixed::from_int(1500);
    pr.hall.supply_provides = Fixed::from_int(15);
    pr.hall.radius = Fixed::from_int(2);

    pr.worker.hp = pr.worker.hp_max = Fixed::from_int(45);
    pr.worker.speed = Fixed::from_int(3);
    pr.worker.radius = Fixed::from_ratio(1, 2);
    pr.worker.carry_amount = 5;
    pr.worker.mine_time = Fixed::from_ratio(1, 2);
    pr.worker.supply_uses = Fixed::from_int(1);
    pr.worker.is_worker = true;

    pr.mineral.resource_left = 1600;
    pr.mineral.radius = Fixed::from_ratio(3, 4);

    pr.producer.hp = pr.producer.hp_max = Fixed::from_int(1000);
    pr.producer.radius = Fixed::from_ratio(3, 2);

    pr.supply.hp = pr.supply.hp_max = Fixed::from_int(400);
    pr.supply.supply_provides = Fixed::from_int(8);
    pr.supply.radius = Fixed::from_ratio(5, 4);

    pr.geyser.is_gas = true;
    pr.geyser.resource_left = 2000;
    pr.geyser.radius = Fixed::from_ratio(3, 2);

    pr.army.hp = pr.army.hp_max = Fixed::from_int(45);
    pr.army.wpn_damage = Fixed::from_int(6);
    pr.army.wpn_period = Fixed::from_ratio(55, 64);
    pr.army.wpn_range = Fixed::from_int(5);
    pr.army.speed = Fixed::from_int(3);
    pr.army.radius = Fixed::from_ratio(1, 2);
    pr.army.supply_uses = Fixed::from_int(1);

    MeleeSetup s;
    s.players.push_back(map_melee_player(pr, st.s0x(), st.s0y(), st.cx, st.cy, worker_count, patches));
    s.players.push_back(map_melee_player(pr, st.s1x(), st.s1y(), st.cx, st.cy, worker_count, patches));
    return s;
}

MeleeSetup melee_setup_for_map(const formats::LoadedMap& map, const data::Catalog& cat,
                               int worker_count, int patches,
                               const data::UpgradeCatalog* up,
                               const std::vector<std::string>* researched_p0,
                               const std::vector<std::string>* researched_p1) {
    using sim::Fixed;
    MapMeleeStarts st = map_melee_starts(map);

    MeleeProtos pr;
    pr.hall = make_unit(cat, "CommandCenter", 0);
    pr.hall.speed = Fixed();
    pr.worker = make_unit(cat, "SCV", 0);
    pr.worker.is_worker = true;
    pr.mineral = make_unit(cat, "MineralField", -1);
    pr.mineral.player = -1;
    pr.mineral.speed = Fixed();
    pr.producer = make_unit(cat, "Barracks", 0);
    pr.producer.speed = Fixed();
    pr.supply = make_unit(cat, "SupplyDepot", 0);
    pr.supply.speed = Fixed();
    pr.geyser = make_unit(cat, "VespeneGeyser", -1);
    pr.geyser.player = -1;
    pr.geyser.speed = Fixed();
    pr.geyser.is_gas = true;
    pr.army = make_unit(cat, "Marine", 0);
    if (worker_count < 0) {
        const int authored = cat.race_starting_unit_count("Terr", "SCV");
        worker_count = authored > 0 ? authored : kStartingWorkers;
    }
    for (const data::StartSlot& sl : cat.race_start_roster("Terr"))
        if (sl.unit == "SCV") pr.worker_offsets = sl.offsets;
    const data::UnitCost mcost = data::unit_cost(cat, "Marine");
    const data::UnitCost scost = data::unit_cost(cat, "SCV");
    const data::UnitCost dcost = data::unit_cost(cat, "SupplyDepot");
    const data::UnitCost bcost = data::unit_cost(cat, "Barracks");

    data::Production prod;
    prod.build(cat);
    auto secs = [&](const char* id, int fallback) {
        double t = prod.time_of(id);
        return t > 0.0 ? Fixed::from_raw(int(t * double(Fixed::kOne) + 0.5)) : Fixed::from_int(fallback);
    };

    MeleeSetup s;
    for (int side = 0; side < 2; ++side) {
        const int sx = side ? st.s1x() : st.s0x(), sy = side ? st.s1y() : st.s0y();
        MeleePlayerSetup p = map_melee_player(pr, sx, sy, st.cx, st.cy, worker_count, patches);
        p.worker_mineral_cost = scost.minerals > 0 ? scost.minerals : 50;
        p.worker_build_time = secs("SCV", 12);
        p.supply_mineral_cost = dcost.minerals > 0 ? dcost.minerals : 100;
        p.supply_build_time = secs("SupplyDepot", 21);
        p.producer_mineral_cost = bcost.minerals > 0 ? bcost.minerals : 150;
        p.producer_gas_cost = bcost.gas;
        p.producer_build_time = secs("Barracks", 46);
        p.army_mineral_cost = mcost.minerals;
        p.army_gas_cost = mcost.gas;
        p.army_build_time = secs("Marine", 18);
        p.army_threshold = 5;
        for (int t = 0; t < 5; ++t) p.wave_ladders[std::size_t(t)] = low_tier_wave_ladder(0, t);
        p.wave_phases = low_tier_wave_ladder(0, 2);
        if (const std::vector<std::string>* r = side == 0 ? researched_p0 : researched_p1;
            up && r && !r->empty()) {
            apply_unit_upgrades(cat, *up, "Marine", *r, p.army_unit);
            apply_unit_upgrades(cat, *up, "SCV", *r, p.worker);
            apply_unit_upgrades(cat, *up, "Barracks", *r, p.producer);
            apply_unit_upgrades(cat, *up, "SupplyDepot", *r, p.supply_unit);
        }
        s.players.push_back(p);
    }
    return s;
}

}

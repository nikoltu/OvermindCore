#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"

namespace omc::app {

std::unordered_map<std::string, sim::DeadFootprint> build_dead_footprints(const data::Catalog& cat) {
    std::unordered_map<std::string, sim::DeadFootprint> out;
    for (const std::string& unit : cat.ids("CUnit")) {
        const std::string print = cat.scalar("CUnit", unit, "DeadFootprint").value_or("");
        if (print.empty() || !cat.find("CFootprint", print)) continue;
        sim::DeadFootprint d;
        d.no_building = cat.pathing_footprint_offsets(print, "Place", true);
        if (cat.footprint_min_border_weight(print) != 1) {
            if (cat.footprint_has_layer(print, "Pathing")) d.no_walking = cat.pathing_footprint_offsets(print, "Pathing");
            else d.no_walking = cat.footprint_shape_offsets(print);
        }
        const double time = cat.scalar_num("CUnit", unit, "DeathTime").value_or(-1.0);
        d.lasting = time < 0.0;
        if (!d.lasting) d.time = sim::Fixed::from_double(time);
        out.emplace(unit, std::move(d));
    }
    return out;
}

}

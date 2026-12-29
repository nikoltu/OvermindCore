#pragma once

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/data/morph_records.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct MorphStepPlan {
    std::string unit;
    sim::Fixed at;
    bool type = true;
    bool vitals = false;
};

inline double morph_lock_seconds(const data::MorphSpec& ms, bool lock_order) {
    return lock_order ? std::max(ms.morph_time, ms.order_time) : ms.morph_time;
}

inline std::vector<MorphStepPlan> morph_step_plan(const data::MorphSpec& ms, double lock_s) {
    std::vector<MorphStepPlan> out;
    for (const data::MorphSpec::Stage& st : ms.stages) {
        const sim::Fixed at = sim::Fixed::from_double(std::min(st.type_at, lock_s));
        const sim::Fixed vat = sim::Fixed::from_double(std::min(st.vitals_at, lock_s));
        if (vat <= at) {
            out.push_back({st.unit, at, true, true});
        } else {
            out.push_back({st.unit, at, true, false});
            out.push_back({st.unit, vat, false, true});
        }
    }
    return out;
}

std::optional<sim::BehaviorInstance> morph_behavior_instance(const data::Catalog& cat, const std::string& beh);

inline bool morph_start_delay_default() {
    const char* on = std::getenv("OMC_MORPH_START_DELAY");
    if (on && std::string(on) == "1") return true;
    return std::getenv("OMC_MORPH_START_DELAY_OLD") == nullptr;
}

inline sim::MorphExtras morph_extras(const data::Catalog& cat, const data::MorphSpec& ms, bool start_delay,
                                     bool behaviors) {
    sim::MorphExtras x;
    if (start_delay) {
        x.delay_min = sim::Fixed::from_double(std::max(0.0, ms.random_delay_min));
        x.delay_max = sim::Fixed::from_double(std::max(0.0, ms.random_delay_max));
    }
    if (behaviors) {
        for (const std::string& beh : ms.behavior_on)
            if (auto b = morph_behavior_instance(cat, beh)) x.behaviors_on.push_back(std::move(*b));
        for (const std::string& beh : ms.behavior_off) x.behaviors_off.push_back(behavior_id_hash(beh));
    }
    return x;
}

}

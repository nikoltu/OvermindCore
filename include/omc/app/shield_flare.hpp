#pragma once
#include <algorithm>
#include <string>
#include <vector>

#include "omc/render/actor_rules.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct ShieldFlareSpec {
    std::string facer;
    std::string model;
    std::vector<std::string> clip;
    bool destroy_on_clip_end = false;
    float damage_min = 0.0f, damage_max = 0.0f;
    float radius_min = 0.0f, radius_max = 0.0f;
    std::string color_macro;
    std::string ripple;
    std::string ripple_model;
    std::vector<std::string> ripple_clip;
    bool melee_tint = false;
    bool valid() const { return !model.empty() && !clip.empty(); }
};

float shield_flare_num(const data::Catalog& cat, const std::string& fam, const std::string& id, const char* field);

ShieldFlareSpec shield_flare_spec(const data::Catalog& cat, const std::string& impact_actor = "ShieldImpact");

inline float shield_flare_radius(const ShieldFlareSpec& s, float damage) {
    if (s.damage_max <= s.damage_min) return s.radius_min;
    const float k = std::min(1.0f, std::max(0.0f, (damage - s.damage_min) / (s.damage_max - s.damage_min)));
    return s.radius_min + (s.radius_max - s.radius_min) * k;
}

}

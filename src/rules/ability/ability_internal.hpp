#pragma once

#include "omc/rules/ability.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

using sim::Fixed;

struct TreeBuild {
    bool full_validators = false;
    std::vector<std::string>* full_tolerated = nullptr;
    bool weapon_tree = false;
    bool launch_effect = false;
    std::string weapon_display;
    bool autocast_validators = false;
};

std::uint32_t filter_attr_bit(const std::string& tok);
void buff_attr_bonus(const data::Catalog::BehaviorBuff& bb, std::uint32_t& attr, Fixed& amount);
void parse_ability_filters(const data::Catalog& cat, const std::string& abil_id,
                           AbilityBuild& b);
Fixed cabil_energy(const data::Catalog& cat, const std::string& id);
Fixed cabil_life(const data::Catalog& cat, const std::string& id);
Fixed cabil_cooldown(const data::Catalog& cat, const std::string& id);
std::uint8_t target_filter_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored);
int32_t build_effect_rec(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b, int depth);
int32_t build_effect(const data::Catalog& cat, const TreeBuild& tb, const std::string& effect_id, AbilityBuild& b);
bool set_launches_missile(const data::Catalog& cat, const std::string& eff, int depth);
bool set_channels(const data::Catalog& cat, const std::string& eff, int depth);
void bind_cast_times(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b);

struct WhichUnitRef {
    std::string value, effect;
    bool on_caster() const { return value == "Caster" || value == "CasterUnit" || value == "Source"; }
};

WhichUnitRef which_unit(const data::Catalog& cat, const char* family, const std::string& id);
std::vector<sim::VitalGate> parse_effect_vital_gates(const data::Catalog& cat,
                                                     const std::string& eff);
void parse_ability_validators(const data::Catalog& cat, const std::string& eff,
                              AbilityBuild& b);
int32_t create_unit_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                         AbilityBuild& b, int depth);
int32_t launch_missile_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                            AbilityBuild& b, int depth);
int32_t enum_area_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                       AbilityBuild& b, int depth);
int32_t create_persistent_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                               AbilityBuild& b, int depth);
int32_t damage_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b);
int32_t apply_behavior_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                            AbilityBuild& b, int depth);
std::string effect_cap_value(const data::Catalog& cat, const std::string& eff, const char* field);
bool persistent_steps_from_source(const data::Catalog& cat, const std::string& eff);
int compile_validator(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                      int depth, bool inverted, bool strict = false, bool skip_dash = false);
void attach_validators(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, sim::EffectNode& n,
                       std::vector<std::string>* unbuilt = nullptr);
void fill_buff_fields(const data::Catalog::BehaviorBuff& bbv, sim::EffectNode& n);
bool area_growth_old();
double area_radius_bonus(const data::Catalog& cat, const std::string& eff);
bool growing_area(const AbilityBuild& t);
void mark_growing_area(AbilityBuild& t);

}

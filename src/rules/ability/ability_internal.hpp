#pragma once

#include "omc/rules/ability.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

using sim::Fixed;

struct TreeBuild {
    bool full_validators = false;
    std::vector<std::string>* full_tolerated = nullptr;
    std::vector<std::string>* uncompiled = nullptr;
    bool weapon_tree = false;
    bool launch_effect = false;
    std::string weapon_display;
    bool autocast_validators = false;
    bool until_destroyed = false;
    bool ability_tree = false;
    bool effect_fields = false;
    std::uint32_t weapon_tag = 0;
    bool reads_effect_fields() const { return ability_tree || effect_fields; }
    bool outer_is_source = false;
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

bool response_chance_old();
std::int32_t response_chance(const data::Catalog::DamageResponse& response);

struct WhichUnitRef {
    std::string value, effect;
    bool on_caster(bool outer_too = false) const {
        return value == "Caster" || value == "CasterUnit" || value == "Source" || (outer_too && value == "Outer");
    }
};

WhichUnitRef which_unit(const data::Catalog& cat, const char* family, const std::string& id);
std::vector<sim::VitalGate> parse_effect_vital_gates(const data::Catalog& cat, const std::string& eff,
                                                     bool outer_is_source);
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
void read_period_steps(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n, AbilityBuild& b);
void read_death_response(const data::Catalog& cat, const TreeBuild& tb, const std::string& beh, sim::EffectNode& n, AbilityBuild& b,
                         int depth);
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
bool teleport_effect_old();
bool weapon_effect_fields(const data::Catalog& cat, const std::string& eff, int depth);
bool read_edge_shifts(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n);
bool campaign_tree_old();
bool campaign_field(const std::string& name, const std::string& index, const std::string& value, sim::EffectNode* n);
void read_lasting_rates(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n);
void read_campaign_fields(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n);
bool campaign_payload(const sim::EffectNode& n);
bool damage_parts(const sim::EffectNode& n);
bool campaign_tree(const AbilityBuild& b);
bool read_area_excludes(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n, AbilityBuild& b);
bool read_leech(const std::string& vital, double part, sim::EffectNode& n);
bool impact_frame(const std::string& sub, const std::string& field, const std::string& value, const std::string& frame,
                  sim::EffectNode& n, AbilityBuild& b);
void keep_frames(const AbilityBuild& b, std::size_t first, sim::EffectNode& n);
int32_t apply_force_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b);
int32_t nothing_node(AbilityBuild& b);
bool effect_without_data(const data::Catalog& cat, const std::string& eff);
bool search_without_child(const data::Catalog& cat, const std::string& eff);
double area_radius_bonus(const data::Catalog& cat, const std::string& eff);
bool growing_area(const AbilityBuild& t);
bool field_parts(const AbilityBuild& t);
bool more_parts(const data::Catalog& cat, const std::string& eff, const AbilityBuild& t, const AbilityBuild& flat);
bool field_filters(const data::Catalog& cat, const std::string& eff);
void mark_growing_area(AbilityBuild& t);
bool timed_marks(const AbilityBuild& t);
void read_marker_count(const data::Catalog& cat, const std::string& vid, sim::ValidatorOp& op);

}

#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

struct EffectExtras {
    int32_t charge_delta = 0;
    int32_t search_min_count = 0;
    std::uint32_t dmg_weapon_tag = 0;
    bool dmg_folded = false;
    Fixed beh_life_regen{};
    bool persist_offsets_repeat = false;
    std::pair<Fixed, Fixed> persist_initial_shift{}, persist_expire_shift{};
    Fixed beh_sight_cap{Fixed::from_int(-1)};
    Fixed beh_time_scale{Fixed::from_int(1)}, beh_speed_floor{Fixed::from_int(-1)};
    bool force_by_amount = false, force_from_source = false;
    Fixed beh_shields_max{}, beh_sight_bonus{};
    Fixed beh_energy_cost{Fixed::from_int(1)}, beh_regen_life{Fixed::from_int(1)}, beh_regen_shields{Fixed::from_int(1)}, beh_regen_energy{Fixed::from_int(1)};
    Fixed beh_queue_rate{Fixed::from_int(1)}, beh_progress_rate{Fixed::from_int(1)};
    bool beh_detected = false;
    std::uint8_t area_exclude = 0;
    bool area_at_point = false, area_on_unit = false, area_spares_own = false;
    Fixed leech_life, leech_shields, leech_energy;
    std::vector<std::uint32_t> area_exclude_frames{};
    bool ctx_frame_point = false;
    bool persist_keeps_frames = false;
    Fixed dmg_frac_max_life, dmg_frac_max_shields, dmg_frac_max_energy;
    std::vector<std::pair<std::uint32_t, Fixed>> other_bonuses{};
};

struct BehaviorExtras {
    Fixed life_regen{};
    Fixed sight_cap{Fixed::from_int(-1)}, speed_floor{Fixed::from_int(-1)};
    Fixed time_scale{Fixed::from_int(1)};
    Fixed shields_max{}, sight_bonus{};
    Fixed energy_cost{Fixed::from_int(1)}, regen_life{Fixed::from_int(1)}, regen_shields{Fixed::from_int(1)}, regen_energy{Fixed::from_int(1)};
    Fixed queue_rate{Fixed::from_int(1)}, progress_rate{Fixed::from_int(1)};
    bool detected = false;
};

}

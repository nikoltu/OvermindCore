#pragma once
#include "omc/sim/types.hpp"

namespace omc::sim {

constexpr std::int32_t kGatherCommand = 0, kReturnCommand = 1;
constexpr std::int32_t kStageHarvest = 2, kStageWaitToReturn = 3, kStageDropOff = 6, kStageCancel = -4;
constexpr std::int32_t kMorphCommand = -2, kStageMorphStart = -2, kStageMorphEnd = -6;
constexpr std::int32_t kStageApproach = 0, kStageCast = 3, kStageFinish = 5, kStageBail = 6;

bool harvest_stages_old();
bool morph_stages_old();
bool harvest_cancel_old();

inline bool same_resource(const Unit& a, const Unit& b) { return a.is_gas == b.is_gas && a.resource_kind == b.resource_kind; }

}

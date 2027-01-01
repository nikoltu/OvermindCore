#pragma once

#include <cstdint>
#include <string>

namespace omc::app::shell {

bool graphics_locks_old();
bool touch_shadow_row_old();
constexpr int kNoShadows = 2;
int graphics_allowed(const std::string& row, int level, int shaders);
std::uint32_t graphics_locks(const std::string& row, int shaders);
inline bool item_locked(std::uint32_t locked, int item) { return item >= 0 && item < 32 && (locked >> item & 1u) != 0; }
int next_open(std::uint32_t locked, int from, int step, int count);

}

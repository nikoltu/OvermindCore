#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

void paint_countdown(RetailGlue* rg, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, int cx, int cy, int diameter,
                     const std::string& digit);

std::string countdown_digit(float left_ms);

}

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::render {

struct LookNumbers {
    double mean[3] = {0, 0, 0};
    double low = 0, middle = 0, high = 0;
    std::size_t broken = 0;
};

float half_value(std::uint16_t half);
LookNumbers light_numbers(const std::vector<std::uint16_t>& rgba);
LookNumbers screen_numbers(const std::vector<std::uint8_t>& rgba);
const char* look_part_name(int part);
std::string look_head();
std::string look_row(const std::string& trial, int part, const char* stage, const LookNumbers& n);

}

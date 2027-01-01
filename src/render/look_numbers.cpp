#include "look_numbers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace omc::render {

float half_value(std::uint16_t half) {
    const int exponent = (half >> 10) & 31, rest = half & 1023;
    const float size = exponent == 31 ? (rest ? std::nanf("") : HUGE_VALF)
                       : exponent     ? std::ldexp(float(rest + 1024), exponent - 25)
                                      : std::ldexp(float(rest), -24);
    return half & 0x8000 ? -size : size;
}

static double share(std::vector<float>& v, double part) {
    if (v.empty()) return 0.0;
    const auto at = v.begin() + std::ptrdiff_t(part * double(v.size() - 1) + 0.5);
    std::nth_element(v.begin(), at, v.end());
    return double(*at);
}

template <class T, class Value>
static LookNumbers numbers(const std::vector<T>& rgba, const Value& value) {
    LookNumbers out;
    std::vector<float> bright;
    bright.reserve(rgba.size() / 4);
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        const float c[3] = {value(rgba[i]), value(rgba[i + 1]), value(rgba[i + 2])};
        if (!std::isfinite(c[0] + c[1] + c[2])) {
            ++out.broken;
            continue;
        }
        for (std::size_t k = 0; k < 3; ++k) out.mean[k] += double(c[k]);
        bright.push_back((c[0] + c[1] + c[2]) / 3.0f);
    }
    for (double& m : out.mean) m /= double(std::max<std::size_t>(bright.size(), 1));
    out.low = share(bright, 0.05);
    out.middle = share(bright, 0.5);
    out.high = share(bright, 0.95);
    return out;
}

LookNumbers light_numbers(const std::vector<std::uint16_t>& rgba) {
    return numbers(rgba, [](std::uint16_t v) { return half_value(v); });
}

LookNumbers screen_numbers(const std::vector<std::uint8_t>& rgba) {
    return numbers(rgba, [](std::uint8_t v) { return float(v); });
}

const char* look_part_name(int part) {
    static const char* const names[] = {"whole", "1-flat", "2-key", "3-fill-and-back", "4-lamps", "5-shine", "6-glow", "7-mirror"};
    return part >= 0 && part < 8 ? names[part] : "?";
}

std::string look_head() { return "trial\tpart\tstage\tred\tgreen\tblue\tmean\tp5\tp50\tp95\tbroken\n"; }

std::string look_row(const std::string& trial, int part, const char* stage, const LookNumbers& n) {
    char line[256];
    std::snprintf(line, sizeof(line), "\t%s\t%s\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%zu\n", look_part_name(part), stage, n.mean[0], n.mean[1], n.mean[2],
                  (n.mean[0] + n.mean[1] + n.mean[2]) / 3.0, n.low, n.middle, n.high, n.broken);
    return trial + line;
}

}

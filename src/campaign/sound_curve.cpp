#include "omc/campaign/sound_curve.hpp"

#include <algorithm>
#include <cctype>

#include "omc/campaign/mission_natives_state.hpp"

namespace omc::campaign {

namespace {

constexpr std::int64_t kMillion = 1000000;
constexpr std::size_t kMostSteps = 64;
constexpr std::int64_t kRootsOfTwo[16] = {1518500250, 1276901417, 1170923762, 1121280436, 1097253708, 1085434106, 1079572136, 1076653033,
                                          1075196443, 1074468888, 1074105294, 1073923544, 1073832680, 1073787251, 1073764537, 1073753181};

bool read_number(const std::string& s, std::size_t& at, std::int64_t& millionths) {
    const bool minus = at < s.size() && s[at] == '-';
    if (at < s.size() && (s[at] == '-' || s[at] == '+')) ++at;
    const auto digit = [&] { return at < s.size() && std::isdigit(static_cast<unsigned char>(s[at])) != 0; };
    bool any = false;
    std::int64_t whole = 0, part = 0, unit = kMillion;
    for (; digit(); ++at, any = true) whole = std::min<std::int64_t>(whole * 10 + (s[at] - '0'), kMillion * 1000);
    if (at < s.size() && s[at] == '.')
        for (++at; digit(); ++at, any = true) part += (unit /= 10) * (s[at] - '0');
    millionths = (whole * kMillion + part) * (minus ? -1 : 1);
    return any;
}

}

bool noise_curve_old() { return native_switch("OMC_NOISE_CURVE_OLD"); }

sim::Fixed sound_factor(std::int64_t millionths, SoundUnit unit) {
    const std::int64_t most = 400 * kMillion, octave = unit == SoundUnit::Decibel ? 6020600 : 12 * kMillion;
    const std::int64_t turns = std::clamp(millionths, -most, most) * 65536 / octave;
    const std::int64_t whole = turns >> 16, part = turns & 0xFFFF;
    std::int64_t v = std::int64_t(1) << 30;
    for (int k = 0; k < 16; ++k)
        if (part & (0x8000 >> k)) v = (v * kRootsOfTwo[k]) >> 30;
    const std::int64_t shift = 18 - whole;
    if (shift <= 0 || (v >> shift) > 0x7FFFFFFF) return sim::Fixed::from_raw(0x7FFFFFFF);
    return sim::Fixed::from_raw(shift > 40 ? 0 : std::int32_t((v + (std::int64_t(1) << (shift - 1))) >> shift));
}

bool read_sound_curve(const std::string& value, SoundUnit unit, std::vector<SoundStep>& out) {
    out.clear();
    std::size_t at = value.find_first_not_of(' ');
    if (at == std::string::npos) return true;
    const std::size_t cut = std::min(value.find(' ', at), value.size());
    const std::string shape = value.substr(at, cut - at);
    if (shape != "Linear" && shape != "Logarithmic" && (shape != "Inverse" || unit != SoundUnit::Semitone)) return false;
    at = cut;
    std::int64_t before = 0;
    const auto blank = [&] { at = std::min(value.find_first_not_of(' ', at), value.size()); };
    for (blank(); at < value.size(); blank()) {
        std::int64_t level = 0, when = 0;
        if (out.size() >= kMostSteps || !read_number(value, at, level) || at >= value.size() || value[at] != '@') return false;
        ++at;
        if (!read_number(value, at, when) || when < 0) return false;
        out.push_back({sound_factor(level, unit), std::max<std::int64_t>(when / 1000 - before, 0)});
        before += out.back().over;
        blank();
        if (at < value.size() && value[at++] != ',') return false;
    }
    return true;
}

}

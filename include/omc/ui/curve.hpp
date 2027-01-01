#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::core {
struct XmlNode;
}

namespace omc::ui {

enum class CurveWord : std::uint8_t { Linear, Fast, Slow, Smooth, Auto, Step };

inline constexpr float kCurveFastSlope = 2.0f, kCurveSlowSlope = 0.0f;

struct LoopKey {
    float t = 0.0f, v = 0.0f;
    CurveWord in = CurveWord::Linear, out = CurveWord::Linear;
};

bool curve_words_old();
bool curve_word(const std::string& text, CurveWord& out);
bool read_curve_words(const core::XmlNode& key, LoopKey& out, std::string* unknown = nullptr);
float curve_value(const std::vector<LoopKey>& keys, double seconds, bool repeats);

}

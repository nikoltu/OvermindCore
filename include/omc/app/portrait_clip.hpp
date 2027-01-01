#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/anim.hpp"

namespace omc::app {

struct PortraitClipShown {
    int sequence = -1;
    double ms = 0.0;
};

inline int portrait_sequence_of(const formats::Model& model, const std::string& props) {
    for (std::size_t i = 0; i < model.sequences.size(); ++i)
        if (model.sequences[i].name == props) return int(i);
    std::vector<std::string> words;
    std::string word;
    for (const char ch : props + " ") {
        if (ch != ' ' && ch != ',') {
            word += ch;
            continue;
        }
        if (!word.empty()) words.push_back(word);
        word.clear();
    }
    return words.empty() ? -1 : render::select_sequence(model, words, 0);
}

inline PortraitClipShown portrait_clip_at(const formats::Model& model, const std::string& clip, double ms, bool loops, bool holds, const std::string& base, double base_ms,
                                          bool base_holds) {
    PortraitClipShown out{portrait_sequence_of(model, clip), std::max(0.0, ms)};
    const auto length = [&] { return out.sequence < 0 ? 0.0 : double(model.sequences[std::size_t(out.sequence)].length_ms()); };
    if (!loops && !holds && (out.sequence < 0 || out.ms >= length())) {
        const double over = std::max(0.0, ms - length());
        out = {portrait_sequence_of(model, base.empty() ? "Stand" : base), base.empty() ? over : std::max(0.0, base_ms)};
        holds = !base.empty() && base_holds;
    }
    if (holds) out.ms = std::min(out.ms, std::max(0.0, length() - 1.0));
    return out;
}

}

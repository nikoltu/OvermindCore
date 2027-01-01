#include "omc/ui/curve.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iterator>

#include "omc/core/xml.hpp"
#include "omc/ui/layout.hpp"

namespace omc::ui {

namespace {

constexpr double kSteepest = 3.0;

double slope(const LoopKey& a, const LoopKey& b) { return b.t > a.t ? (double(b.v) - a.v) / (double(b.t) - a.t) : 0.0; }

struct Sides {
    double before = 0.0, after = 0.0;
    double span_before = 0.0, span_after = 0.0;
    bool has_before = false, has_after = false;
};

Sides sides_of(const std::vector<LoopKey>& k, std::size_t i, bool joined) {
    Sides s;
    const auto put = [&k](std::size_t a, bool& has, double& rate, double& span) {
        has = true;
        rate = slope(k[a], k[a + 1]);
        span = double(k[a + 1].t) - k[a].t;
    };
    const std::size_t last = k.size() - 1;
    if (i > 0) put(i - 1, s.has_before, s.before, s.span_before);
    else if (joined) put(last - 1, s.has_before, s.before, s.span_before);
    if (i < last) put(i, s.has_after, s.after, s.span_after);
    else if (joined) put(0, s.has_after, s.after, s.span_after);
    return s;
}

double through(const Sides& s) {
    if (!s.has_before) return s.after;
    if (!s.has_after) return s.before;
    const double span = s.span_before + s.span_after;
    return span > 0.0 ? (s.before * s.span_after + s.after * s.span_before) / span : 0.0;
}

double rate_at(const std::vector<LoopKey>& k, std::size_t i, CurveWord word, double own, bool joined) {
    switch (word) {
        case CurveWord::Fast: return own * kCurveFastSlope;
        case CurveWord::Slow: return own * kCurveSlowSlope;
        case CurveWord::Smooth: return through(sides_of(k, i, joined));
        case CurveWord::Auto: {
            const Sides s = sides_of(k, i, joined);
            if (!s.has_before || !s.has_after || s.before * s.after <= 0.0) return 0.0;
            const double most = kSteepest * std::min(std::fabs(s.before), std::fabs(s.after));
            return std::clamp(through(s), -most, most);
        }
        default: return own;
    }
}

}

bool curve_words_old() {
    static const bool old = std::getenv("OMC_CURVE_WORDS_OLD") != nullptr;
    return old;
}

bool curve_word(const std::string& text, CurveWord& out) {
    std::string low;
    for (const char c : text) low += char(std::tolower(static_cast<unsigned char>(c)));
    static constexpr const char* kNames[] = {"linear", "fast", "slow", "smooth", "auto", "step"};
    for (std::size_t i = 0; i < std::size(kNames); ++i)
        if (low == kNames[i]) {
            out = CurveWord(i);
            return true;
        }
    return false;
}

bool read_curve_words(const core::XmlNode& key, LoopKey& out, std::string* unknown) {
    if (curve_words_old()) return true;
    bool ok = true;
    const auto take = [&](const char* name, CurveWord* first, CurveWord* second) {
        std::string text = key.attr_or(name, "");
        CurveWord word = CurveWord::Linear;
        if (text.empty()) return;
        if (const std::size_t comma = text.find(','); second && comma != std::string::npos && !controllers_old()) {
            CurveWord last = CurveWord::Linear;
            std::string tail = text.substr(comma + 1);
            tail.erase(0, tail.find_first_not_of(' '));
            if (curve_word(text.substr(0, comma), word) && curve_word(tail, last)) {
                *first = word;
                *second = last;
                return;
            }
        }
        if (!curve_word(text, word)) {
            ok = false;
            if (unknown) *unknown = std::string(name) + " " + text;
            return;
        }
        *first = word;
        if (second) *second = word;
    };
    take("inout", &out.in, &out.out);
    if (!controllers_old()) take("inOut", &out.in, &out.out);
    take("in", &out.in, nullptr);
    take("out", &out.out, nullptr);
    return ok;
}

float curve_value(const std::vector<LoopKey>& keys, double seconds, bool repeats) {
    if (keys.empty()) return 0.0f;
    if (seconds < keys.front().t) return keys.front().v;
    std::size_t i = keys.size() - 1;
    while (i > 0 && seconds < keys[i].t) --i;
    if (i + 1 >= keys.size()) return keys.back().v;
    const LoopKey &a = keys[i], &b = keys[i + 1];
    const double span = double(b.t) - a.t;
    if (span <= 0.0) return b.v;
    if (a.out == CurveWord::Step || b.in == CurveWord::Step) return a.v;
    const double u = (seconds - a.t) / span;
    if (a.out == CurveWord::Linear && b.in == CurveWord::Linear) return float(a.v + (double(b.v) - a.v) * u);
    const bool joined = repeats && keys.front().t == 0.0f && keys.front().v == keys.back().v;
    const double own = slope(a, b), d0 = rate_at(keys, i, a.out, own, joined) * span, d1 = rate_at(keys, i + 1, b.in, own, joined) * span;
    const double u2 = u * u, u3 = u2 * u;
    return float(a.v * (2.0 * u3 - 3.0 * u2 + 1.0) + d0 * (u3 - 2.0 * u2 + u) + b.v * (3.0 * u2 - 2.0 * u3) + d1 * (u3 - u2));
}

}

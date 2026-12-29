#include "omc/audio/echo.hpp"

#include <algorithm>
#include <cmath>

namespace omc::audio {

namespace {

constexpr double kFitCombSeconds[] = {0.0297, 0.0371, 0.0411, 0.0437};
constexpr double kFitPassSeconds[] = {0.0050, 0.0017};
constexpr double kFitSideSeconds = 0.0005;
constexpr double kPassGain = 0.7;
constexpr double kQuiet = 1.0e-3;

}

void Echo::set(const EchoLook& look, std::uint64_t blend_frames) {
    if (look == look_) return;
    const bool tune = look.decay_seconds != look_.decay_seconds || look.damping != look_.damping;
    const double wet = look.wet;
    if (wet <= 0.0) {
        look_.wet = 0.0;
    } else {
        look_ = look;
        if (tune)
            for (Side& s : sides_)
                for (std::size_t k = 0; k < s.combs.size(); ++k)
                    s.combs[k].feedback = std::pow(kQuiet, double(s.combs[k].data.size()) / double(rate_) / std::max(look_.decay_seconds, 0.05));
    }
    wet_.go(std::clamp(wet, 0.0, 1.0), blend_frames);
}

void Echo::set_rate(std::uint32_t rate) {
    if (rate == rate_ || !rate) return;
    rate_ = rate;
    sides_.clear();
    tail_ = 0;
}

void Echo::build(int channels) {
    if (int(sides_.size()) == channels) return;
    sides_.assign(std::size_t(channels), {});
    for (int c = 0; c < channels; ++c) {
        Side& s = sides_[std::size_t(c)];
        const auto line = [&](double seconds) {
            Line l;
            l.data.assign(std::max<std::size_t>(1, std::size_t((seconds + kFitSideSeconds * double(c)) * double(rate_))), 0.0);
            return l;
        };
        for (const double seconds : kFitCombSeconds) {
            s.combs.push_back(line(seconds));
            Line& l = s.combs.back();
            l.feedback = std::pow(kQuiet, double(l.data.size()) / double(rate_) / std::max(look_.decay_seconds, 0.05));
        }
        for (const double seconds : kFitPassSeconds) s.passes.push_back(line(seconds));
    }
}

void Echo::add(const std::vector<double>& in, std::vector<double>& out, std::size_t frames, int channels) {
    build(channels);
    if (look_.wet > 0.0) tail_ = std::uint64_t(look_.decay_seconds * double(rate_));
    for (std::size_t f = 0; f < frames; ++f) {
        const double wet = wet_.at(f);
        for (int c = 0; c < channels; ++c) {
            Side& s = sides_[std::size_t(c)];
            const std::size_t at = f * std::size_t(channels) + std::size_t(c);
            double sum = 0.0;
            for (Line& l : s.combs) {
                const double heard = l.data[l.at];
                l.low = heard + (l.low - heard) * look_.damping;
                l.data[l.at] = in[at] + l.low * l.feedback;
                l.at = (l.at + 1) % l.data.size();
                sum += heard;
            }
            sum /= double(s.combs.size());
            for (Line& l : s.passes) {
                const double heard = l.data[l.at];
                const double next = sum + heard * kPassGain;
                l.data[l.at] = next;
                l.at = (l.at + 1) % l.data.size();
                sum = heard - next * kPassGain;
            }
            out[at] += sum * wet;
        }
    }
    wet_.advance(frames);
    if (look_.wet <= 0.0) tail_ -= std::min<std::uint64_t>(tail_, frames);
    if (!sounding()) sides_.clear();
}

}

#include "omc/audio/voice_limit.hpp"

#include <algorithm>

namespace omc::audio {

SoundVerdict VoiceLimit::judge(const std::vector<LiveSound>& oldest_first, const SoundAsk& ask) const {
    SoundVerdict out;
    std::vector<const LiveSound*> live;
    for (const LiveSound& l : oldest_first) {
        if (by_loudness_ && !ask.sound.line.empty() && l.line == ask.sound.line) {
            if (!ask.sound.pinned && (l.pinned || l.priority > ask.sound.priority)) return SoundVerdict{};
            out.leave.push_back(l.id);
        } else {
            live.push_back(&l);
        }
    }
    const auto drop = [&](std::vector<const LiveSound*>::iterator it) {
        out.leave.push_back((*it)->id);
        live.erase(it);
    };
    const auto same = [&](const LiveSound* l) { return l->sound == ask.sound.sound; };
    const int count = int(std::count_if(live.begin(), live.end(), same));
    if (!ask.sound.pinned && ask.mute_same > 0 && count >= ask.mute_same) return SoundVerdict{};
    if (ask.stop_same > 0 && count >= ask.stop_same) {
        if (ask.prevent && !ask.sound.pinned) return SoundVerdict{};
        auto worst = live.end();
        for (auto it = live.begin(); it != live.end(); ++it)
            if (same(*it) && !(*it)->pinned && (worst == live.end() || (by_loudness_ && (*it)->loudness < (*worst)->loudness))) worst = it;
        if (worst != live.end()) drop(worst);
        else if (!ask.sound.pinned) return SoundVerdict{};
    }
    if (int(live.size()) >= most_) {
        if (ask.only_free) return SoundVerdict{};
        auto worst = live.end();
        const auto goes_first = [&](const LiveSound& a, const LiveSound& b) {
            if (a.priority != b.priority) return a.priority < b.priority;
            if (by_loudness_ && a.kept != b.kept) return b.kept;
            return by_loudness_ && a.loudness < b.loudness;
        };
        for (auto it = live.begin(); it != live.end(); ++it)
            if (!(*it)->pinned && (worst == live.end() || goes_first(**it, **worst))) worst = it;
        if (worst == live.end()) {
            out.play = ask.sound.pinned;
            return out.play ? out : SoundVerdict{};
        }
        const LiveSound& w = **worst;
        const bool gives_way = ask.sound.pinned || w.priority < ask.sound.priority ||
                               (by_loudness_ && w.priority == ask.sound.priority && !w.kept && (ask.sound.kept || w.loudness <= ask.sound.loudness));
        if (!gives_way) return SoundVerdict{};
        drop(worst);
    }
    out.play = true;
    return out;
}

}

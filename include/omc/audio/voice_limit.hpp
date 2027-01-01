#pragma once

#include <string>
#include <vector>

namespace omc::audio {

struct LiveSound {
    int id = -1;
    std::string sound;
    std::string line;
    int priority = 32;
    float loudness = 1.0f;
    bool kept = false;
    bool pinned = false;
};

struct SoundAsk {
    LiveSound sound;
    int stop_same = 0;
    int mute_same = 0;
    bool prevent = false;
    bool only_free = false;
};

struct SoundVerdict {
    bool play = false;
    std::vector<int> leave;
};

class VoiceLimit {
public:
    static constexpr int kMost = 24;

    explicit VoiceLimit(int most = kMost, bool by_loudness = true) : most_(most), by_loudness_(by_loudness) {}
    void set_most(int most) { most_ = most; }
    SoundVerdict judge(const std::vector<LiveSound>& oldest_first, const SoundAsk& ask) const;

private:
    int most_;
    bool by_loudness_;
};

}

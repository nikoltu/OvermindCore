#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "omc/render/scene.hpp"

namespace omc::render {

class ClipMemory {
public:
    void follow(std::vector<SceneInstance>& scene, double clock_ms);
    void forget() { seen_.clear(); }

private:
    struct Turning {
        std::uint32_t seq = 0;
        float time_ms = 0.0f;
        int turns = 0;
    };

    struct Spent {
        int seq = -1, turns = 0;
        float end_ms = 0.0f, since_ms = -1.0f, rate = 1.0f;
        double fx_ms = 0.0, scaled_ms = 0.0, gone_ms = 0.0;
        bool split = false, tail_split = false;
    };

    struct Seen {
        const formats::Model* model = nullptr;
        std::uint64_t frame = 0;
        double run_ms = 0.0, scaled_ms = 0.0;
        int seq = -1, turns = 0;
        float time_ms = 0.0f, rate = 1.0f, since_ms = -1.0f;
        bool split = false;
        std::vector<Turning> layers;
        std::vector<Spent> spent;
    };

    void turn(SceneInstance& inst, Seen& s, bool same);
    void change(SceneInstance& inst, Seen& s, double step_ms);
    void add_tails(const SceneInstance& inst, Seen& s, double step_ms);

    std::unordered_map<std::uint64_t, Seen> seen_;
    std::vector<SceneInstance> tails_;
    std::uint64_t frame_ = 0;
};

}

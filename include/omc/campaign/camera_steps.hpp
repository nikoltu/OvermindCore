#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::campaign {

enum class CameraStepKind : std::uint8_t { Apply, Save, Restore };

struct CameraStep {
    CameraStepKind kind = CameraStepKind::Apply;
    std::uint64_t seq = 0;
    bool aimed = false;
    double x = 0, y = 0;
    bool whole = false;
    std::vector<std::pair<std::string, float>> values;
    double seconds = 0;
    double slow_part = 0;
};

class CameraSteps {
public:
    void add(CameraStep step) {
        constexpr std::size_t kKept = 64;
        step.seq = ++seq_;
        steps_.push_back(std::move(step));
        if (steps_.size() > kKept) steps_.erase(steps_.begin());
    }
    const std::vector<CameraStep>& steps() const { return steps_; }

private:
    std::vector<CameraStep> steps_;
    std::uint64_t seq_ = 0;
};

}

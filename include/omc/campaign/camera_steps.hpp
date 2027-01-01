#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::campaign {

double glide_part(double part, double slow);

enum class CameraStepKind : std::uint8_t { Apply, Save, Restore, LookAt };

struct CameraStep {
    CameraStepKind kind = CameraStepKind::Apply;
    std::uint64_t seq = 0;
    bool aimed = false;
    double x = 0, y = 0;
    bool whole = false;
    std::vector<std::pair<std::string, float>> values;
    double seconds = 0;
    double slow_part = 0;
    std::int64_t tick = -1;
};

class CameraSteps {
public:
    void add(CameraStep step);
    const std::vector<CameraStep>& steps() const { return steps_; }
    std::uint64_t last() const { return seq_; }
    void take(std::vector<CameraStep> steps, std::uint64_t last) {
        steps_ = std::move(steps);
        seq_ = last;
    }

private:
    std::vector<CameraStep> steps_;
    std::uint64_t seq_ = 0;
};

}

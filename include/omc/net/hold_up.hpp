#pragma once

#include <deque>
#include <utility>

namespace omc::net {

class HoldUp {
public:
    void note(double now_ms, bool holding, double keep_ms);
    double within(double now_ms, double window_ms) const;

private:
    std::deque<std::pair<double, double>> spans_;
    double last_ = -1.0;
    bool open_ = false;
};

}

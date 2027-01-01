#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "omc/session/replay.hpp"

namespace omc::app {

struct SaveJob {
    OrderLog log;
    std::vector<TimedOrder> last;
    const std::vector<TimedOrder>* live = nullptr;
    std::size_t orders = 0;
    std::string path;
    std::function<void(bool)> done;
};

class SaveWriter {
public:
    static constexpr std::size_t kOrdersAFrame = 512;

    SaveWriter() = default;
    SaveWriter(const SaveWriter&) = delete;
    SaveWriter& operator=(const SaveWriter&) = delete;
    ~SaveWriter();

    void add(SaveJob job);
    void step();
    void wait();
    bool busy() const { return !jobs_.empty(); }

private:
    void copy(std::size_t most);
    void start();
    void finish();

    std::deque<SaveJob> jobs_;
    std::thread worker_;
    std::atomic<bool> written_{false};
    bool good_ = false;
    bool running_ = false;
};

}

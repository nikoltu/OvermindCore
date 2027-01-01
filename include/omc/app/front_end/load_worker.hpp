#pragma once

#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

namespace omc::app {

class LoadWorker {
public:
    LoadWorker() = default;
    ~LoadWorker();
    LoadWorker(const LoadWorker&) = delete;
    LoadWorker& operator=(const LoadWorker&) = delete;

    static bool old();
    void start(std::function<void()> work);
    bool busy() const { return thread_.joinable(); }
    bool ended(std::chrono::milliseconds wait);
    void settle();
    void on_frame(const std::function<void()>& run);

private:
    bool serve(std::chrono::milliseconds wait);

    std::thread thread_;
    std::mutex mu_;
    std::condition_variable cv_;
    const std::function<void()>* asked_ = nullptr;
    std::exception_ptr asked_error_;
    std::exception_ptr error_;
    bool over_ = false;
};

float load_bar(float shown, std::size_t done, std::size_t total, float step_ms, float dt_ms);

}

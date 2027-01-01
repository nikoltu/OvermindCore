#include "omc/app/front_end/load_worker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "omc/core/frame_prof.hpp"

namespace omc::app {

namespace {

const LoadWorker*& working_here() {
    static thread_local const LoadWorker* worker = nullptr;
    return worker;
}

}

LoadWorker::~LoadWorker() {
    try {
        settle();
    } catch (...) {
    }
}

bool LoadWorker::old() {
    static const bool off = std::getenv("OMC_LOAD_WORKER_OLD") != nullptr;
    return off;
}

void LoadWorker::start(std::function<void()> work) {
    settle();
    over_ = false;
    error_ = nullptr;
    thread_ = std::thread([this, work = std::move(work)] {
        render::frame_prof_muted() = true;
        working_here() = this;
        std::exception_ptr failed;
        try {
            work();
        } catch (...) {
            failed = std::current_exception();
        }
        const std::lock_guard<std::mutex> hold(mu_);
        error_ = failed;
        over_ = true;
        cv_.notify_all();
    });
}

bool LoadWorker::serve(std::chrono::milliseconds wait) {
    const auto until = std::chrono::steady_clock::now() + wait;
    std::unique_lock<std::mutex> hold(mu_);
    while (cv_.wait_until(hold, until, [this] { return over_ || asked_; }) && !over_) {
        const std::function<void()>* run = asked_;
        hold.unlock();
        std::exception_ptr failed;
        try {
            (*run)();
        } catch (...) {
            failed = std::current_exception();
        }
        hold.lock();
        asked_ = nullptr;
        asked_error_ = failed;
        cv_.notify_all();
    }
    return over_;
}

bool LoadWorker::ended(std::chrono::milliseconds wait) {
    if (!busy()) return true;
    if (!serve(wait)) return false;
    thread_.join();
    if (error_) std::rethrow_exception(std::exchange(error_, nullptr));
    return true;
}

void LoadWorker::settle() {
    while (!ended(std::chrono::milliseconds(100))) {
    }
}

void LoadWorker::on_frame(const std::function<void()>& run) {
    if (working_here() != this) return run();
    std::unique_lock<std::mutex> hold(mu_);
    asked_ = &run;
    cv_.notify_all();
    cv_.wait(hold, [this] { return !asked_; });
    if (asked_error_) std::rethrow_exception(std::exchange(asked_error_, nullptr));
}

float load_bar(float shown, std::size_t done, std::size_t total, float step_ms, float dt_ms) {
    constexpr float kStepMs = 600.0f, kEaseMs = 120.0f;
    if (!total) return 0.0f;
    const float part = done < total ? 0.9f * (1.0f - std::exp(-std::max(step_ms, 0.0f) / kStepMs)) : 0.0f;
    const float want = std::min(1.0f, (float(done) + part) / float(total));
    return std::max(shown, shown + (want - shown) * (1.0f - std::exp(-std::max(dt_ms, 0.0f) / kEaseMs)));
}

}

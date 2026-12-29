#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <type_traits>
#include <utility>

namespace omc::render {

constexpr std::size_t kMostFramesInFlight = 2;

inline std::size_t frames_in_flight() {
    static const std::size_t n = [] {
        const char* e = std::getenv("OMC_FRAMES_IN_FLIGHT");
        const int v = e ? std::atoi(e) : int(kMostFramesInFlight);
        return v < 1 ? std::size_t(1) : v > int(kMostFramesInFlight) ? kMostFramesInFlight : std::size_t(v);
    }();
    return n;
}

class FrameRing {
public:
    explicit FrameRing(std::size_t count = 1) : count_(count < 1 ? 1 : count > kMostFramesInFlight ? kMostFramesInFlight : count) {}
    FrameRing(const FrameRing&) = delete;
    FrameRing& operator=(const FrameRing&) = delete;
    ~FrameRing() { dead_.clear(); }

    std::size_t count() const { return count_; }
    std::size_t slot() const { return std::size_t(frame_ % count_); }
    std::size_t held() const { return dead_.size(); }

    template <class T>
    void keep(T&& dead) {
        static_assert(!std::is_lvalue_reference<T>::value, "only what is given away can be kept");
        auto held = std::make_unique<Held<T>>(std::move(dead));
        if (count_ > 1) dead_.push_back({frame_, std::move(held)});
    }
    template <class T>
    void keep_from_last(T&& dead) {
        static_assert(!std::is_lvalue_reference<T>::value, "only what is given away can be kept");
        auto held = std::make_unique<Held<T>>(std::move(dead));
        if (count_ > 1 && frame_ > 0) dead_.push_back({frame_ - 1, std::move(held)});
    }
    template <class F>
    void after(F then) {
        if (count_ == 1) then();
        else dead_.push_back({frame_, std::make_unique<Then<F>>(std::move(then))});
    }

    void started() {
        if (frame_ >= count_) release(frame_ - count_);
    }
    void submitted() { ++frame_; }
    void idle() {
        if (frame_ > 0) release(frame_ - 1);
    }

private:
    struct Dead {
        virtual ~Dead() = default;
        virtual void run() {}
    };
    template <class T>
    struct Held : Dead {
        explicit Held(T&& t) : what(std::move(t)) {}
        T what;
    };
    template <class F>
    struct Then : Dead {
        explicit Then(F&& f) : what(std::move(f)) {}
        void run() override { what(); }
        F what;
    };
    struct Entry {
        std::uint64_t frame;
        std::unique_ptr<Dead> dead;
    };
    void release(std::uint64_t done) {
        while (!dead_.empty() && dead_.front().frame <= done) {
            const Entry e = std::move(dead_.front());
            dead_.pop_front();
            e.dead->run();
        }
    }

    std::size_t count_;
    std::uint64_t frame_ = 0;
    std::deque<Entry> dead_;
};

}

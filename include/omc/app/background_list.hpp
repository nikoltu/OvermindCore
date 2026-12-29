#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace omc::app {

template <class Item>
class BackgroundList {
public:
    using Scan = std::function<std::vector<Item>(const std::vector<Item>& before, const std::atomic<bool>& stop)>;

    BackgroundList() = default;
    BackgroundList(const BackgroundList&) = delete;
    BackgroundList& operator=(const BackgroundList&) = delete;
    ~BackgroundList() {
        stop_.store(true);
        if (worker_.joinable()) worker_.join();
    }

    const std::vector<Item>& items() const { return items_; }
    bool fresh() const { return have_; }
    bool due() const { return !worker_.joinable() && (!have_ || Clock::now() >= next_); }

    bool poll(const Scan& scan, bool here = false) {
        if (here) return !std::exchange(have_, true) && take(scan({}, stop_));
        const bool changed = worker_.joinable() && done_.load() && finish();
        if (due()) begin(scan);
        return changed;
    }

    bool wait(const Scan& scan) {
        bool changed = poll(scan);
        while (worker_.joinable()) {
            changed = finish() || changed;
            if (!have_) changed = poll(scan) || changed;
        }
        return changed;
    }

    void refresh(bool reread) {
        have_ = false;
        stale_ = worker_.joinable();
        reread_ = reread_ || reread;
    }

    template <class Pred>
    void drop(Pred pred) {
        items_.erase(std::remove_if(items_.begin(), items_.end(), pred), items_.end());
        refresh(false);
    }

private:
    using Clock = std::chrono::steady_clock;

    void begin(const Scan& scan) {
        done_.store(false);
        const bool reread = std::exchange(reread_, false);
        try {
            worker_ = std::thread([this, scan, before = reread ? std::vector<Item>() : items_] {
                const Clock::time_point from = Clock::now();
                try {
                    fresh_ = scan(before, stop_);
                    good_ = true;
                } catch (const std::exception&) {
                    good_ = false;
                }
                spent_ = Clock::now() - from;
                done_.store(true);
            });
        } catch (const std::system_error&) {
            next_ = Clock::now() + std::chrono::seconds(2);
            have_ = true;
        }
    }

    bool finish() {
        worker_.join();
        next_ = Clock::now() + std::max<Clock::duration>(std::chrono::seconds(2), spent_ * 20);
        if (std::exchange(stale_, false)) return false;
        have_ = true;
        return good_ && take(std::move(fresh_));
    }

    bool take(std::vector<Item> now) {
        const bool same = now.size() == items_.size() &&
                          std::equal(now.begin(), now.end(), items_.begin(), [](const Item& a, const Item& b) { return a.same(b); });
        if (!same) items_ = std::move(now);
        return !same;
    }

    std::vector<Item> items_, fresh_;
    std::thread worker_;
    std::atomic<bool> done_{false}, stop_{false};
    bool have_ = false, stale_ = false, reread_ = false, good_ = false;
    Clock::duration spent_{};
    Clock::time_point next_{};
};

}

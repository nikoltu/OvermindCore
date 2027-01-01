#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace omc::core {

class RowPool {
public:
    static RowPool& instance() {
        static RowPool* pool = new RowPool();
        return *pool;
    }

    static bool& here_only() {
        static thread_local bool on = false;
        return on;
    }

    int workers() const { return int(threads_.size()); }

    void run(int y0, int y1, int chunk, const std::function<void(int, int)>& fn) {
        if (y1 <= y0) return;
        bool expected = false;
        if (threads_.empty() || here_only() || !busy_.compare_exchange_strong(expected, true)) {
            fn(y0, y1);
            return;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            job_ = &fn;
            next_.store(y0);
            end_ = y1;
            chunk_ = std::max(1, chunk);
            pending_ = int(threads_.size());
            error_ = nullptr;
            ++gen_;
        }
        cv_.notify_all();
        std::exception_ptr mine;
        try {
            work();
        } catch (...) {
            mine = std::current_exception();
            next_.store(end_);
        }
        std::exception_ptr theirs;
        {
            std::unique_lock<std::mutex> lk(mu_);
            done_cv_.wait(lk, [this] { return pending_ == 0; });
            job_ = nullptr;
            theirs = error_;
            error_ = nullptr;
        }
        busy_.store(false);
        if (mine) std::rethrow_exception(mine);
        if (theirs) std::rethrow_exception(theirs);
    }

private:
    RowPool() {
        unsigned hw = std::thread::hardware_concurrency();
        int n = hw > 1 ? int(hw) - 1 : 0;
        n = std::min(n, 5);
        if (const char* e = std::getenv("OMC_UI_PAINT_THREADS")) n = std::max(0, std::min(15, std::atoi(e)));
        for (int i = 0; i < n; ++i) {
            threads_.emplace_back([this] { loop(); });
            threads_.back().detach();
        }
    }

    void work() {
        const std::function<void(int, int)>& fn = *job_;
        for (;;) {
            const int a = next_.fetch_add(chunk_);
            if (a >= end_) break;
            fn(a, std::min(end_, a + chunk_));
        }
    }

    void loop() {
        unsigned long long seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [&] { return gen_ != seen; });
                seen = gen_;
            }
            std::exception_ptr err;
            try {
                work();
            } catch (...) {
                err = std::current_exception();
                next_.store(end_);
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (err && !error_) error_ = err;
                --pending_;
            }
            done_cv_.notify_one();
        }
    }

    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable cv_, done_cv_;
    const std::function<void(int, int)>* job_ = nullptr;
    std::atomic<int> next_{0};
    int end_ = 0, chunk_ = 1, pending_ = 0;
    unsigned long long gen_ = 0;
    std::atomic<bool> busy_{false};
    std::exception_ptr error_;
};

inline std::atomic<bool>& par_rows_serial() {
    static std::atomic<bool> serial{false};
    return serial;
}

inline void par_rows(int y0, int y1, long long work, const std::function<void(int, int)>& fn) {
    if (y1 - y0 < 16 || work < 40000 || par_rows_serial().load()) {
        fn(y0, y1);
        return;
    }
    RowPool& p = RowPool::instance();
    const int parts = (p.workers() + 1) * 4;
    p.run(y0, y1, std::max(4, (y1 - y0 + parts - 1) / parts), fn);
}

}

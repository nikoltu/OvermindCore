#include "omc/app/front_end/save_writer.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <system_error>
#include <utility>

namespace omc::app {

SaveWriter::~SaveWriter() {
    if (worker_.joinable()) worker_.join();
}

void SaveWriter::add(SaveJob job) {
    job.log.orders.clear();
    job.log.orders.reserve(job.orders + job.last.size());
    jobs_.push_back(std::move(job));
    static const bool old = std::getenv("OMC_SAVE_WORKER_OLD") != nullptr;
    if (old) wait();
}

void SaveWriter::copy(std::size_t most) {
    for (SaveJob& job : jobs_) {
        std::vector<TimedOrder>& orders = job.log.orders;
        if (!job.live) continue;
        const std::size_t from = orders.size(), count = std::min(most, job.orders - from);
        orders.insert(orders.end(), job.live->begin() + std::ptrdiff_t(from), job.live->begin() + std::ptrdiff_t(from + count));
        most -= count;
        if (orders.size() < job.orders) return;
        orders.insert(orders.end(), std::make_move_iterator(job.last.begin()), std::make_move_iterator(job.last.end()));
        job.live = nullptr;
    }
}

void SaveWriter::start() {
    running_ = true;
    good_ = false;
    written_.store(false);
    const auto write = [this, log = &jobs_.front().log, path = &jobs_.front().path] {
        try {
            good_ = write_order_log_file(*log, *path);
        } catch (const std::exception&) {
            good_ = false;
        }
        *log = OrderLog{};
        written_.store(true);
    };
    try {
        worker_ = std::thread(write);
    } catch (const std::system_error&) {
        write();
    }
}

void SaveWriter::finish() {
    if (worker_.joinable()) worker_.join();
    running_ = false;
    const SaveJob job = std::move(jobs_.front());
    jobs_.pop_front();
    if (job.done) job.done(good_);
}

void SaveWriter::step() {
    if (jobs_.empty()) return;
    copy(kOrdersAFrame);
    if (running_ && written_.load()) finish();
    if (!running_ && !jobs_.empty() && !jobs_.front().live) start();
}

void SaveWriter::wait() {
    while (!jobs_.empty()) {
        copy(std::size_t(-1));
        if (!running_) start();
        finish();
    }
}

}

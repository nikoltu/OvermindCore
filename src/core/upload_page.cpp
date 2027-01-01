#include "omc/core/upload_page.hpp"

#include <algorithm>
#include <atomic>
#include <exception>

namespace omc::core {

UploadPages& UploadPages::shared() {
    static UploadPages all;
    return all;
}

void UploadPages::offer(const void* owner, const Make& make) {
    const std::lock_guard<std::mutex> hold(lock_);
    if (!owner_) {
        owner_ = owner;
        make_ = make;
    }
    if (owner_ != owner) return;
    ++round_;
    pages_.erase(std::remove_if(pages_.begin(), pages_.end(), [this](Kept& k) {
        if (k.page.use_count() > 1) k.used = round_;
        return k.used + kRoundsAway < round_;
    }), pages_.end());
}

void UploadPages::withdraw(const void* owner) {
    const std::lock_guard<std::mutex> hold(lock_);
    if (owner_ != owner) return;
    for (Kept& k : pages_) k.page->close();
    pages_.clear();
    make_ = {};
    owner_ = nullptr;
}

std::shared_ptr<UploadPage> UploadPages::take(std::size_t bytes) {
    const std::lock_guard<std::mutex> hold(lock_);
    if (!make_) return nullptr;
    for (Kept& k : pages_) {
        if (k.page->bytes() != bytes || k.page.use_count() > 1) continue;
        std::atomic_thread_fence(std::memory_order_acquire);
        k.used = round_;
        return k.page;
    }
    std::shared_ptr<UploadPage> page;
    try {
        page = make_(bytes);
    } catch (const std::exception&) {
        return nullptr;
    }
    if (page) pages_.push_back({page, round_});
    return page;
}

std::size_t UploadPages::count() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return pages_.size();
}

}

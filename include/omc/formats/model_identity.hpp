#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace omc::formats {

class ModelIdentity {
public:
    ModelIdentity() : token_(fresh()) {}
    ModelIdentity(const ModelIdentity&) : token_(fresh()) {}
    ModelIdentity(ModelIdentity&& o) noexcept : token_(std::exchange(o.token_, fresh())) {}
    ModelIdentity& operator=(const ModelIdentity& o) {
        if (this != &o) token_ = fresh();
        return *this;
    }
    ModelIdentity& operator=(ModelIdentity&& o) noexcept {
        if (this != &o) token_ = std::exchange(o.token_, fresh());
        return *this;
    }

    std::uint64_t value() const { return *token_; }
    std::weak_ptr<const std::uint64_t> watch() const { return token_; }

private:
    static std::shared_ptr<const std::uint64_t> fresh() {
        static std::atomic<std::uint64_t> next{1};
        return std::make_shared<const std::uint64_t>(next.fetch_add(1, std::memory_order_relaxed));
    }
    std::shared_ptr<const std::uint64_t> token_;
};

}

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

namespace omc::formats {

inline std::uint32_t model_file_key(std::string_view path) {
    const auto plain = [](char c) { return c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
    constexpr std::string_view kRoot = "sc2assets/";
    for (std::size_t at = 0; at + kRoot.size() <= path.size(); ++at) {
        std::size_t n = 0;
        while (n < kRoot.size() && plain(path[at + n]) == kRoot[n]) ++n;
        if (n < kRoot.size()) continue;
        path.remove_prefix(at + n);
        break;
    }
    if (path.empty()) return 0;
    std::uint32_t h = 2166136261u;
    for (const char c : path) h = (h ^ static_cast<unsigned char>(plain(c))) * 16777619u;
    return h ? h : 1u;
}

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

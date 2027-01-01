#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace omc::core {

class UploadPage {
public:
    UploadPage(std::uint8_t* at, std::size_t bytes) : at_(at), bytes_(bytes) {}
    virtual ~UploadPage() = default;
    UploadPage(const UploadPage&) = delete;
    UploadPage& operator=(const UploadPage&) = delete;

    std::size_t bytes() const { return bytes_; }

    template <class Use>
    bool use(const Use& with) {
        const std::lock_guard<std::mutex> hold(lock_);
        if (!at_) return false;
        with(at_);
        return true;
    }

    bool open() const {
        const std::lock_guard<std::mutex> hold(lock_);
        return at_ != nullptr;
    }

    void close() {
        const std::lock_guard<std::mutex> hold(lock_);
        at_ = nullptr;
        release();
    }

protected:
    virtual void release() {}

private:
    mutable std::mutex lock_;
    std::uint8_t* at_;
    std::size_t bytes_;
};

class UploadPages {
public:
    using Make = std::function<std::shared_ptr<UploadPage>(std::size_t bytes)>;
    static constexpr std::uint64_t kRoundsAway = 120;

    static UploadPages& shared();
    void offer(const void* owner, const Make& make);
    void withdraw(const void* owner);
    std::shared_ptr<UploadPage> take(std::size_t bytes);
    std::size_t count() const;

private:
    struct Kept {
        std::shared_ptr<UploadPage> page;
        std::uint64_t used = 0;
    };
    mutable std::mutex lock_;
    const void* owner_ = nullptr;
    Make make_;
    std::vector<Kept> pages_;
    std::uint64_t round_ = 0;
};

}

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace omc::app {

class ReplayStates {
  public:
    struct Entry {
        int tick = 0;
        std::size_t bytes = 0;
        std::uint64_t hash = 0;
        std::shared_ptr<const void> state;
    };
    static constexpr int kIntervalSeconds = 20;
    static std::size_t default_limit();

    void configure(int interval_ticks, std::size_t limit_bytes);
    bool wants(int tick) const { return limit_ > 0 && tick % interval_ == 0; }
    const Entry* at(int tick) const;
    const Entry* before(int tick) const;
    void add(Entry e);
    void clear();
    std::size_t size() const { return entries_.size(); }
    std::size_t bytes() const { return bytes_; }
    std::size_t limit() const { return limit_; }
    int interval() const { return interval_; }

  private:
    void thin();
    std::vector<Entry> entries_;
    std::size_t bytes_ = 0;
    std::size_t limit_ = default_limit();
    int interval_ = 0x7fffffff;
};

}

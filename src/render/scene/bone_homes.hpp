#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace omc::render {

class BoneHomes {
public:
    static constexpr std::uint64_t kRoundsAway = 120, kTidyEvery = 32;

    void begin() {
        if (++round_ % kTidyEvery != 0) return;
        for (auto it = homes_.begin(); it != homes_.end();) it = it->second.asked + kRoundsAway < round_ ? homes_.erase(it) : std::next(it);
        idle_.clear();
        for (std::size_t k = 0; k < slots_.size(); ++k)
            if (slots_[k].used + kRoundsAway < round_) idle_.push_back(k);
    }

    std::uint64_t name(std::uint64_t thing) {
        Home& h = homes_[thing];
        if (h.counted != round_) {
            h.counted = round_;
            h.same = 0;
        }
        h.asked = round_;
        const std::uint64_t n = h.same++;
        return n == 0 ? thing : (thing ^ (n * 0x9e3779b97f4a7c15ull)) * 0xff51afd7ed558ccdull;
    }

    std::size_t take(std::uint64_t name, std::size_t bones) {
        const auto it = homes_.find(name);
        if (it != homes_.end() && it->second.slot < slots_.size() && slots_[it->second.slot].used != round_ && slots_[it->second.slot].bones >= bones) return use(it->second.slot);
        for (std::size_t k = 0; k < idle_.size(); ++k) {
            const std::size_t at = idle_[k];
            if (slots_[at].used + kRoundsAway >= round_ || slots_[at].bones < bones) continue;
            idle_.erase(idle_.begin() + std::ptrdiff_t(k));
            return use(at);
        }
        slots_.push_back({0, (bones + 31) & ~std::size_t(31)});
        return use(slots_.size() - 1);
    }

    void stay(std::uint64_t name, std::size_t slot) {
        Home& h = homes_[name];
        h.slot = slot;
        h.asked = round_;
    }

    std::size_t slots() const { return slots_.size(); }

private:
    struct Home {
        std::size_t slot = ~std::size_t(0);
        std::uint64_t asked = 0, counted = 0, same = 0;
    };

    struct Slot {
        std::uint64_t used = 0;
        std::size_t bones = 0;
    };

    std::size_t use(std::size_t at) {
        slots_[at].used = round_;
        return at;
    }

    std::unordered_map<std::uint64_t, Home> homes_;
    std::vector<Slot> slots_;
    std::vector<std::size_t> idle_;
    std::uint64_t round_ = kRoundsAway;
};

}

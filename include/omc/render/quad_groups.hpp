#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace omc::render {

template <class Quad, class Key>
class QuadGroups {
public:
    void begin() {
        most_ = std::max(most_, quads_.size());
        if (++frames_ >= kWindow) {
            trim(quads_);
            trim(group_);
            trim(index_);
            trim(depth_);
            frames_ = most_ = 0;
        }
        quads_.clear();
        group_.clear();
        groups_.clear();
        last_ = 0;
    }
    void add(const Key& key, const Quad& quad) {
        if (last_ >= groups_.size() || !(groups_[last_].key == key)) {
            last_ = 0;
            while (last_ < groups_.size() && !(groups_[last_].key == key)) ++last_;
            if (last_ == groups_.size()) groups_.push_back({key, 0, 0});
        }
        ++groups_[last_].count;
        group_.push_back(std::uint32_t(last_));
        quads_.push_back(quad);
    }
    std::size_t quads() const { return quads_.size(); }
    std::size_t held_bytes() const {
        return quads_.capacity() * sizeof(Quad) + (group_.capacity() + index_.capacity()) * sizeof(std::uint32_t) + depth_.capacity() * sizeof(float) +
               groups_.capacity() * sizeof(Group);
    }
    template <class FarFirst, class Each>
    void in_order(const FarFirst& far_first, const Each& each) {
        std::size_t at = 0;
        for (Group& g : groups_) {
            g.first = at;
            at += g.count;
        }
        index_.resize(quads_.size());
        for (std::size_t i = 0; i < quads_.size(); ++i) index_[groups_[group_[i]].first++] = std::uint32_t(i);
        depth_.resize(quads_.size());
        for (std::size_t i = 0; i < quads_.size(); ++i) depth_[i] = quads_[i].depth;
        order_.clear();
        for (std::size_t i = 0; i < groups_.size(); ++i) order_.push_back(i);
        std::sort(order_.begin(), order_.end(), [&](std::size_t a, std::size_t b) { return groups_[a].key < groups_[b].key; });
        for (const std::size_t i : order_) {
            const Group& g = groups_[i];
            std::uint32_t* const from = index_.data() + (g.first - g.count);
            if (far_first(g.key)) sort_far_first(from, from + g.count);
            each(g.key, quads_.data(), from, g.count);
        }
    }

private:
    static constexpr std::size_t kWindow = 240, kKeep = 1024;
    struct Group {
        Key key;
        std::size_t count, first;
    };
    template <class T>
    void trim(std::vector<T>& v) const {
        if (v.capacity() <= kKeep || v.capacity() / 4 <= most_) return;
        std::vector<T> less;
        less.reserve(std::max(kKeep, most_ * 2));
        v.swap(less);
    }
    void sort_far_first(std::uint32_t* from, std::uint32_t* to) const {
        const float* d = depth_.data();
        if (std::all_of(from, to, [d](std::uint32_t i) { return d[i] == d[i]; }))
            std::sort(from, to, [d](std::uint32_t a, std::uint32_t b) { return d[a] > d[b] || (d[a] == d[b] && a < b); });
        else
            std::stable_sort(from, to, [d](std::uint32_t a, std::uint32_t b) { return d[a] > d[b]; });
    }

    std::vector<Quad> quads_;
    std::vector<std::uint32_t> group_, index_;
    std::vector<float> depth_;
    std::vector<Group> groups_;
    std::vector<std::size_t> order_;
    std::size_t last_ = 0, most_ = 0, frames_ = 0;
};

}

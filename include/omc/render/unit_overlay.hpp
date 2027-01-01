#pragma once

#include <map>
#include <set>
#include <cstdint>
#include <cstring>
#include <vector>

#include "omc/render/mat4.hpp"

namespace omc::sim {
class World;
}

namespace omc::render {

class StatusLayer {
public:
    static constexpr int kTileW = 64, kTileH = 8;

    void begin(uint32_t view_w, uint32_t view_h) {
        const int cols = (int(view_w) + kTileW - 1) / kTileW, rows = (int(view_h) + kTileH - 1) / kTileH;
        if (cols != cols_ || rows != rows_ || w_ != int(view_w) || h_ != int(view_h)) {
            cols_ = cols;
            rows_ = rows;
            w_ = int(view_w);
            h_ = int(view_h);
            slot_.assign(size_t(cols) * size_t(rows), -1);
        } else {
            for (int t : used_) slot_[size_t(t)] = -1;
        }
        used_.clear();
    }
    int width() const { return w_; }
    int height() const { return h_; }
    int cols() const { return cols_; }

    uint8_t* at(int x, int y) {
        const int t = (y / kTileH) * cols_ + x / kTileW;
        if (slot_[size_t(t)] < 0) open(t);
        return px_.data() + size_t(slot_[size_t(t)]) * kTileBytes + size_t((y % kTileH) * kTileW + x % kTileW) * 4;
    }
    const uint8_t* row(int col, int y) const {
        const int s = slot_[size_t(y / kTileH) * size_t(cols_) + size_t(col)];
        return s < 0 ? nullptr : px_.data() + size_t(s) * kTileBytes + size_t(y % kTileH) * kTileW * 4;
    }
    size_t bytes() const { return px_.capacity() + (slot_.capacity() + used_.capacity()) * sizeof(int); }

private:
    static constexpr size_t kTileBytes = size_t(kTileW) * kTileH * 4;
    void open(int tile) {
        const size_t s = used_.size();
        if (px_.size() < (s + 1) * kTileBytes) px_.resize((s + 1) * kTileBytes);
        std::memset(px_.data() + s * kTileBytes, 0, kTileBytes);
        slot_[size_t(tile)] = int(s);
        used_.push_back(tile);
    }
    std::vector<uint8_t> px_;
    std::vector<int> slot_, used_;
    int cols_ = 0, rows_ = 0, w_ = 0, h_ = 0;
};

class UnitOverlay {
public:
    static constexpr int kRingBaseRadius = 12;
    static constexpr int kRingRadiusPerWorld = 6;
    static constexpr int kRingMaxRadius = 48;
    static constexpr float kRingThickness = 1.3f;

    static constexpr int kBarWidth = 24;
    static constexpr int kBarHeight = 4;
    static constexpr int kBarOffsetY = 16;

    UnitOverlay() = default;

    std::vector<uint8_t> render(const sim::World& w, const Mat4& mvp, uint32_t view_w,
                                uint32_t view_h, const std::vector<uint32_t>& selection,
                                int viewer_player) const;

    struct StatusBarOptions {
        enum class Mode : uint8_t { Normal, Targeting, Selected, Damaged, Always };
        Mode mode = Mode::Normal;
        bool reveal_all = false;
        bool team_colored = false;
        int viewer_player = -1;
        const std::vector<uint32_t>* selection = nullptr;
        const std::vector<float>* anchor_z = nullptr;
        const std::vector<float>* life_trail = nullptr;
        const std::vector<float>* shield_trail = nullptr;
        bool own_rows = false;
        const std::vector<float>* bar_width = nullptr;
        const std::vector<float>* bar_offset = nullptr;
        const std::vector<std::uint8_t>* cargo_ok = nullptr;
        const std::vector<std::uint8_t>* rows_off = nullptr;
        const std::set<uint32_t>* forced = nullptr;
        const std::map<uint32_t, float>* durations = nullptr;
        float px_scale = 1.0f;
    };
    static constexpr std::uint8_t kRowShields = 1, kRowLife = 2, kRowEnergy = 4, kRowProgress = 8, kRowCargo = 16;
    static constexpr int kStatusBarWidth = 60;
    static constexpr int kStatusBarHeight = 7;
    static constexpr int kStatusBarDistance = 34;
    static constexpr int kStatusSegmentValue = 25;
    std::vector<uint8_t> render_status(const sim::World& w, const Mat4& mvp, uint32_t view_w, uint32_t view_h,
                                       const StatusBarOptions& o) const;
    void render_status_into(std::vector<uint8_t>& rgba, int& dirty_y0, int& dirty_y1, const sim::World& w, const Mat4& mvp,
                            uint32_t view_w, uint32_t view_h, const StatusBarOptions& o) const;
    void render_status_layer(StatusLayer& layer, const sim::World& w, const Mat4& mvp, uint32_t view_w, uint32_t view_h,
                             const StatusBarOptions& o) const;

private:
    template <class Buf>
    void draw_status(Buf& rgba, const sim::World& w, const Mat4& mvp, uint32_t view_w, uint32_t view_h, const StatusBarOptions& o) const;
};

}

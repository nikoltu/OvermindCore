#include "omc/platform/display_control.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>

namespace omc::platform {

namespace {

constexpr int kMinWidth = 1024, kMinHeight = 720;
constexpr ScreenMode kWindowSizes[] = {{3840, 2160, 0}, {2560, 1440, 0}, {1920, 1200, 0}, {1920, 1080, 0}, {1680, 1050, 0},
                                       {1600, 900, 0},  {1366, 768, 0},  {1280, 1024, 0}, {1280, 720, 0},  {1024, 768, 0}};

bool larger(const ScreenMode& a, const ScreenMode& b) {
    if (a.w != b.w) return a.w > b.w;
    if (a.h != b.h) return a.h > b.h;
    return a.mhz > b.mhz;
}

}

bool display_modes_old() {
    static const bool old = std::getenv("OMC_DISPLAY_MODES_OLD") != nullptr;
    return old;
}

std::vector<ScreenMode> tidy_modes(std::vector<ScreenMode> raw) {
    raw.erase(std::remove_if(raw.begin(), raw.end(), [](const ScreenMode& m) { return m.w < kMinWidth || m.h < kMinHeight || m.mhz < 0; }), raw.end());
    std::sort(raw.begin(), raw.end(), larger);
    raw.erase(std::unique(raw.begin(), raw.end()), raw.end());
    return raw;
}

std::vector<ScreenMode> screen_sizes(const DisplayInfo& info) {
    std::vector<ScreenMode> out;
    for (const ScreenMode& m : info.modes)
        if (out.empty() || out.back().w != m.w || out.back().h != m.h) out.push_back({m.w, m.h, 0});
    return out;
}

std::vector<ScreenMode> window_sizes(const DisplayInfo& info) {
    std::vector<ScreenMode> out;
    for (const ScreenMode& m : kWindowSizes)
        if (m.w <= info.work_w && m.h <= info.work_h) out.push_back(m);
    const ScreenMode now{info.client_w, info.client_h, 0};
    if (now.w > 0 && now.h > 0 && std::find(out.begin(), out.end(), now) == out.end()) out.push_back(now);
    std::sort(out.begin(), out.end(), larger);
    return out;
}

std::vector<int> screen_rates(const DisplayInfo& info, int w, int h) {
    std::vector<int> out;
    for (const ScreenMode& m : info.modes)
        if (m.w == w && m.h == h && m.mhz > 0) out.push_back(m.mhz);
    return out;
}

ScreenMode fitting_mode(const DisplayInfo& info, const ScreenMode& want) {
    const std::vector<ScreenMode> sizes = screen_sizes(info);
    if (std::find(sizes.begin(), sizes.end(), ScreenMode{want.w, want.h, 0}) == sizes.end()) return info.desktop;
    const std::vector<int> rates = screen_rates(info, want.w, want.h);
    if (rates.empty()) return {want.w, want.h, 0};
    const int aim = want.mhz > 0 ? want.mhz : info.desktop.mhz;
    for (const int r : rates)
        if (aim <= 0 || r <= aim) return {want.w, want.h, r};
    return {want.w, want.h, rates.back()};
}

bool changes_screen(const DisplayInfo& info, const DisplayWish& wish) {
    return wish.mode == kDisplayExclusive && !info.modes.empty() && fitting_mode(info, wish.screen) != info.desktop;
}

void DisplayControl::set_info(DisplayInfo info) {
    const std::lock_guard<std::mutex> hold(m_);
    info_ = std::move(info);
}

DisplayInfo DisplayControl::info() const {
    const std::lock_guard<std::mutex> hold(m_);
    return info_;
}

void DisplayControl::set_wish(const DisplayWish& wish) {
    const std::lock_guard<std::mutex> hold(m_);
    if (wish != wish_) wish_failed_ = false;
    wish_ = wish;
}

void DisplayControl::begin_trial(const DisplayWish& wish, std::int64_t now_ms, int length_ms) {
    const std::lock_guard<std::mutex> hold(m_);
    tried_ = wish;
    tried_once_ = true;
    until_ = now_ms + length_ms;
    end_ = End::None;
}

void DisplayControl::expire(std::int64_t now_ms) {
    if (until_ < 0 || now_ms < until_) return;
    until_ = -1;
    end_ = End::TimedOut;
}

bool DisplayControl::on_trial(std::int64_t now_ms) const {
    const std::lock_guard<std::mutex> hold(m_);
    return until_ >= 0 && now_ms < until_;
}

int DisplayControl::trial_left_ms(std::int64_t now_ms) const {
    const std::lock_guard<std::mutex> hold(m_);
    return until_ >= 0 && now_ms < until_ ? int(until_ - now_ms) : 0;
}

DisplayWish DisplayControl::tried() const {
    const std::lock_guard<std::mutex> hold(m_);
    return tried_;
}

void DisplayControl::end_trial(End how) {
    const std::lock_guard<std::mutex> hold(m_);
    if (until_ < 0) return;
    until_ = -1;
    end_ = how;
    if (how != End::Kept) return;
    wish_ = tried_;
    wish_failed_ = false;
}

void DisplayControl::failed() {
    const std::lock_guard<std::mutex> hold(m_);
    if (until_ >= 0) {
        until_ = -1;
        end_ = End::Failed;
        return;
    }
    wish_failed_ = true;
}

DisplayWish DisplayControl::current(std::int64_t now_ms) {
    const std::lock_guard<std::mutex> hold(m_);
    expire(now_ms);
    if (until_ >= 0) return tried_;
    DisplayWish w = wish_;
    if (w.mode < 0 && tried_once_) w.mode = kDisplayWindowed;
    if (wish_failed_ && w.mode == kDisplayExclusive) w.mode = kDisplayBorderless;
    return w;
}

DisplayControl::End DisplayControl::take_end(std::int64_t now_ms) {
    const std::lock_guard<std::mutex> hold(m_);
    expire(now_ms);
    return std::exchange(end_, End::None);
}

DisplayControl& display_control() {
    static DisplayControl c;
    return c;
}

std::int64_t display_clock_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}

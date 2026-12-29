#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

namespace omc::platform {

struct ScreenMode {
    int w = 0, h = 0, mhz = 0;
    bool operator==(const ScreenMode& o) const { return w == o.w && h == o.h && mhz == o.mhz; }
    bool operator!=(const ScreenMode& o) const { return !(*this == o); }
};

struct DisplayInfo {
    std::vector<ScreenMode> modes;
    ScreenMode desktop;
    int work_w = 0, work_h = 0;
    int client_w = 0, client_h = 0;
};

inline constexpr int kDisplayWindowed = 0, kDisplayBorderless = 1, kDisplayExclusive = 2;
inline constexpr int kDisplayTrialMs = 15000;

struct DisplayWish {
    int mode = -1;
    ScreenMode screen;
    int window_w = 0, window_h = 0, window_pick = 0;
    bool operator==(const DisplayWish& o) const {
        return mode == o.mode && screen == o.screen && window_w == o.window_w && window_h == o.window_h && window_pick == o.window_pick;
    }
    bool operator!=(const DisplayWish& o) const { return !(*this == o); }
};

bool display_modes_old();
std::vector<ScreenMode> tidy_modes(std::vector<ScreenMode> raw);
std::vector<ScreenMode> screen_sizes(const DisplayInfo& info);
std::vector<ScreenMode> window_sizes(const DisplayInfo& info);
std::vector<int> screen_rates(const DisplayInfo& info, int w, int h);
ScreenMode fitting_mode(const DisplayInfo& info, const ScreenMode& want);
bool changes_screen(const DisplayInfo& info, const DisplayWish& wish);

class DisplayControl {
public:
    enum class End { None, Kept, Undone, TimedOut, Failed };

    void set_info(DisplayInfo info);
    DisplayInfo info() const;
    void set_wish(const DisplayWish& wish);
    void begin_trial(const DisplayWish& wish, std::int64_t now_ms, int length_ms = kDisplayTrialMs);
    bool on_trial(std::int64_t now_ms) const;
    int trial_left_ms(std::int64_t now_ms) const;
    DisplayWish tried() const;
    void end_trial(End how);
    void failed();
    DisplayWish current(std::int64_t now_ms);
    End take_end(std::int64_t now_ms);

private:
    void expire(std::int64_t now_ms);
    mutable std::mutex m_;
    DisplayInfo info_;
    DisplayWish wish_, tried_;
    std::int64_t until_ = -1;
    bool wish_failed_ = false, tried_once_ = false;
    End end_ = End::None;
};

DisplayControl& display_control();
std::int64_t display_clock_ms();

}

#include "omc/app/touch_keys.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/mission_hooks.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/platform/screen_size.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

namespace {

constexpr const char* kWays[] = {"Left", "Right", "Up", "Down"};
constexpr char kFire[] = "Space", kBomb[] = "B";
constexpr float kFingerPart = 0.13f;
constexpr float kStickFingers = 1.1f, kFireFingers = 0.8f, kBombFingers = 0.55f, kEdgeFingers = 0.6f;
constexpr float kStillFingers = 0.22f, kPullFingers = 0.9f, kSideways = 0.3827f;
constexpr float kStickWide = 0.45f, kFireFrom = 0.6f, kTopFree = 0.2f;

void ring(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const TouchKeys::Round& c, float inside, float edge) {
    for (int y = std::max(0, int(c.y - c.r)); y <= std::min(int(h) - 1, int(c.y + c.r)); ++y)
        for (int x = std::max(0, int(c.x - c.r)); x <= std::min(int(w) - 1, int(c.x + c.r)); ++x) {
            const float d = std::hypot(float(x) - c.x, float(y) - c.y);
            if (d > c.r) continue;
            const float line = std::max(2.0f, 0.05f * c.r), soft = std::min(1.0f, c.r - d);
            const float a = (d > c.r - line ? edge : inside) * soft;
            draw::blend(out, w, h, x, y, 150, 205, 245, std::uint8_t(255.0f * a));
        }
}

}

bool touch_keys_old() {
    static const bool old = std::getenv("OMC_TOUCH_KEYS_OLD") != nullptr;
    return old;
}

bool TouchKeys::follow(const MissionHooks& hooks, bool camera_locked, float view_w, float view_h) {
    using Script = campaign::MissionScript;
    shown_ = !touch_keys_old() && camera_locked && hooks.wants_key && view_w > 0.0f && view_h > 0.0f &&
             std::all_of(std::begin(kWays), std::end(kWays), [&](const char* key) { return hooks.wants_key(key, 0) && hooks.wants_key(key, Script::kKeyUp); });
    if (!shown_) {
        let_go();
        return false;
    }
    has_fire_ = hooks.wants_key(kFire, 0);
    has_bomb_ = hooks.wants_key(kBomb, 0);
    w_ = view_w;
    h_ = view_h;
    const float known = float(omc::platform::finger_px(view_h)), f = std::min(known > 0.0f ? known : kFingerPart * view_h, 0.25f * view_h);
    const omc::platform::ScreenCover cover = omc::platform::screen_cover();
    const float left = cover.left * view_w, right = view_w * (1.0f - cover.right), bottom = view_h * (1.0f - cover.bottom);
    stick_ = {left + (kEdgeFingers + kStickFingers) * f, bottom - (kEdgeFingers + kStickFingers) * f, kStickFingers * f};
    fire_ = {right - (kEdgeFingers + kFireFingers) * f, bottom - (kEdgeFingers + kFireFingers) * f, kFireFingers * f};
    bomb_ = {fire_.x - (kFireFingers + kBombFingers + 0.3f) * f, bottom - (kEdgeFingers + kBombFingers) * f, kBombFingers * f};
    return true;
}

TouchKeys::Part TouchKeys::part_at(float x, float y, const std::vector<HudRect>& closed) const {
    for (const HudRect& r : closed)
        if (x >= float(r.x0) && x < float(r.x1) && y >= float(r.y0) && y < float(r.y1)) return Part::None;
    if (has_bomb_ && bomb_.on(x, y)) return Part::Bomb;
    if (y < kTopFree * h_) return Part::None;
    if (x < kStickWide * w_) return Part::Stick;
    return has_fire_ && x > kFireFrom * w_ ? Part::Fire : Part::None;
}

const TouchKeys::Finger* TouchKeys::holding(Part part) const {
    for (const auto& [id, f] : fingers_)
        if (f.part == part) return &f;
    return nullptr;
}

void TouchKeys::let_go() { fingers_.clear(); }

void TouchKeys::feed(const std::vector<omc::platform::PointerEvent>& raw, float sx, float sy, const std::vector<HudRect>& closed) {
    using omc::platform::PointerAction;
    for (const omc::platform::PointerEvent& e : raw) {
        if (e.first && e.action == PointerAction::Down) fingers_.clear();
        const float x = e.x * sx, y = e.y * sy;
        if (e.action == PointerAction::Up || e.action == PointerAction::Cancel) {
            fingers_.erase(e.id);
            continue;
        }
        if (e.action != PointerAction::Down && e.action != PointerAction::Move) continue;
        const auto [it, fresh] = fingers_.try_emplace(e.id);
        Finger& f = it->second;
        if (fresh || e.action == PointerAction::Down) {
            f.part = Part::None;
            const Part part = part_at(x, y, closed);
            f = {part == Part::Stick && holding(Part::Stick) ? Part::None : part, x, y, x, y};
            if (f.part == Part::Bomb) taps_.push_back({kBomb, true}), taps_.push_back({kBomb, false});
            continue;
        }
        f.x = x;
        f.y = y;
        const float pull = kPullFingers / kStickFingers * stick_.r, far = std::hypot(f.x - f.x0, f.y - f.y0);
        if (f.part == Part::Stick && far > pull) {
            f.x0 = f.x - (f.x - f.x0) * pull / far;
            f.y0 = f.y - (f.y - f.y0) * pull / far;
        }
    }
}

std::vector<omc::platform::KeyMove> TouchKeys::moves() {
    std::vector<std::string> want;
    if (const Finger* f = shown_ ? holding(Part::Stick) : nullptr) {
        const float dx = f->x - f->x0, dy = f->y - f->y0, far = std::hypot(dx, dy);
        if (far > kStillFingers / kStickFingers * stick_.r) {
            if (std::fabs(dx) > kSideways * far) want.push_back(dx < 0.0f ? "Left" : "Right");
            if (std::fabs(dy) > kSideways * far) want.push_back(dy < 0.0f ? "Up" : "Down");
        }
    }
    if (shown_ && holding(Part::Fire)) want.push_back(kFire);
    std::vector<omc::platform::KeyMove> out;
    for (const std::string& key : down_)
        if (std::find(want.begin(), want.end(), key) == want.end()) out.push_back({key, false});
    for (const std::string& key : want)
        if (std::find(down_.begin(), down_.end(), key) == down_.end()) out.push_back({key, true});
    down_ = want;
    if (shown_) out.insert(out.end(), taps_.begin(), taps_.end());
    taps_.clear();
    return out;
}

void TouchKeys::draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h) const {
    if (!shown_ || out.size() < std::size_t(view_w) * view_h * 4) return;
    const Finger* f = holding(Part::Stick);
    Round base = stick_, knob = stick_;
    if (f) base.x = f->x0, base.y = f->y0;
    knob.x = f ? f->x : base.x;
    knob.y = f ? f->y : base.y;
    knob.r = 0.4f * stick_.r;
    ring(out, view_w, view_h, base, 0.08f, 0.45f);
    ring(out, view_w, view_h, knob, f ? 0.45f : 0.2f, 0.6f);
    if (has_fire_) ring(out, view_w, view_h, fire_, holding(Part::Fire) ? 0.4f : 0.12f, 0.55f);
    if (has_bomb_) ring(out, view_w, view_h, bomb_, holding(Part::Bomb) ? 0.4f : 0.12f, 0.55f);
}

}

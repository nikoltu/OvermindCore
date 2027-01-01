#include "match_internal.hpp"

#include "omc/app/player_options.hpp"
#include "omc/campaign/mission_natives_state.hpp"

namespace omc::app {

float MeleeGame::GroundZ::max_z() const { return game->camera_.max_tier(); }

float CameraRig::max_tier() const {
    float top = 0.0f;
    for (float z : tier_heights) top = z > top ? z : top;
    return top;
}

MinimapExtent CameraRig::minimap_extent() const {
    MinimapExtent e;
    if (script_limits && script_limits->minimap) {
        e.x0 = script_limits->x0; e.y0 = script_limits->y0; e.x1 = script_limits->x1; e.y1 = script_limits->y1;
    } else if (has_playable()) {
        e.x0 = playable_x0; e.y0 = playable_y0; e.x1 = playable_x1; e.y1 = playable_y1;
    } else {
        e.x1 = map_w; e.y1 = map_h;
    }
    return e;
}

void CameraRig::set_vertex_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h) {
    vertex_heights = std::move(grid);
    vertex_w = w;
    vertex_h = h;
}

void CameraRig::set_ground_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h) {
    ground_heights = std::move(grid);
    ground_w = w;
    ground_h = h;
    rebuild_air_layer();
}

float CameraRig::vertex_ground_at(const MatchContext& ctx, float wx, float wy) const {
    if (vertex_heights.empty() || vertex_w < 2 || vertex_h < 2) return ground_z_at(ctx, wx, wy);
    const float x = std::min(std::max(wx, 0.0f), float(vertex_w - 1)), y = std::min(std::max(wy, 0.0f), float(vertex_h - 1));
    const std::uint32_t c = std::min(std::uint32_t(x), vertex_w - 2), r = std::min(std::uint32_t(y), vertex_h - 2);
    const float fx = x - float(c), fy = y - float(r);
    const auto z = [&](std::uint32_t cc, std::uint32_t rr) { return vertex_heights[std::size_t(rr) * vertex_w + cc]; };
    return (z(c, r) * (1.0f - fx) + z(c + 1, r) * fx) * (1.0f - fy) + (z(c, r + 1) * (1.0f - fx) + z(c + 1, r + 1) * fx) * fy;
}

namespace {

constexpr int kAirDilateCells = 2;
constexpr int kAirBlurRadius = 2;
constexpr int kAirBlurPasses = 2;
constexpr int kAirSmoothCells = 2;

}

void CameraRig::rebuild_air_layer() {
    air_layer.clear();
    if (ground_heights.empty() || ground_w == 0 || ground_h == 0) return;
    const int W = int(ground_w), Hh = int(ground_h);
    std::vector<float> a(ground_heights.size()), b(ground_heights.size());
    for (std::size_t k = 0; k < a.size(); ++k) a[k] = std::max(ground_heights[k], air_floor);
    auto pass = [&](const std::vector<float>& in, std::vector<float>& out, int r, bool horizontal, bool take_max) {
        for (int y = 0; y < Hh; ++y)
            for (int x = 0; x < W; ++x) {
                float acc = take_max ? -1e30f : 0.0f;
                for (int k = -r; k <= r; ++k) {
                    int sx = horizontal ? x + k : x, sy = horizontal ? y : y + k;
                    sx = sx < 0 ? 0 : (sx >= W ? W - 1 : sx);
                    sy = sy < 0 ? 0 : (sy >= Hh ? Hh - 1 : sy);
                    const float v = in[std::size_t(sy) * ground_w + std::size_t(sx)];
                    acc = take_max ? std::max(acc, v) : acc + v;
                }
                out[std::size_t(y) * ground_w + std::size_t(x)] = take_max ? acc : acc / float(2 * r + 1);
            }
    };
    for (int d = 0; d < kAirDilateCells; ++d) {
        pass(a, b, 1, true, true);
        pass(b, a, 1, false, true);
    }
    for (int p = 0; p < kAirBlurPasses; ++p) {
        pass(a, b, kAirBlurRadius, true, false);
        pass(b, a, kAirBlurRadius, false, false);
    }
    air_layer = std::move(a);
}

float CameraRig::air_z_at(const MatchContext& ctx, float wx, float wy) const {
    if (!air_layer.empty() && ground_w > 0 && ground_h > 0) {
        const float fx = wx - 0.5f, fy = wy - 0.5f;
        const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
        const float tx = fx - float(x0), ty = fy - float(y0);
        auto at = [&](int gx, int gy) -> float {
            gx = gx < 0 ? 0 : (gx >= int(ground_w) ? int(ground_w) - 1 : gx);
            gy = gy < 0 ? 0 : (gy >= int(ground_h) ? int(ground_h) - 1 : gy);
            return air_layer[std::size_t(gy) * ground_w + std::size_t(gx)];
        };
        const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
        const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
        return a + (b - a) * ty;
    }
    float z = air_floor;
    for (int dy = -kAirSmoothCells; dy <= kAirSmoothCells; ++dy)
        for (int dx = -kAirSmoothCells; dx <= kAirSmoothCells; ++dx)
            z = std::max(z, ground_z_at(ctx, wx + float(dx), wy + float(dy)));
    return z;
}

float CameraRig::ground_z_at(const MatchContext& ctx, float wx, float wy) const {
    if (tier_heights.empty()) return 0.0f;
    const sim::NavGrid& nav = ctx.world.nav();
    if (!nav.configured()) return 0.0f;
    int cx = 0, cy = 0;
    nav.to_cell(sim::Fixed::from_double(double(wx)), sim::Fixed::from_double(double(wy)), cx, cy);
    if (!ground_heights.empty() && ground_w > 0 && ground_h > 0) {
        const float fx = wx - 0.5f, fy = wy - 0.5f;
        const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
        const float tx = fx - float(x0), ty = fy - float(y0);
        auto at = [&](int gx, int gy) -> float {
            gx = gx < 0 ? 0 : (gx >= int(ground_w) ? int(ground_w) - 1 : gx);
            gy = gy < 0 ? 0 : (gy >= int(ground_h) ? int(ground_h) - 1 : gy);
            const std::size_t k = std::size_t(gy) * ground_w + std::size_t(gx);
            return k < ground_heights.size() ? ground_heights[k] : 0.0f;
        };
        const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
        const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
        return a + (b - a) * ty;
    }
    const std::size_t L = std::size_t(nav.level_cell(cx, cy));
    return tier_heights[L < tier_heights.size() ? L : tier_heights.size() - 1];
}

void CameraRig::zoom(float wheel) {
    if (wheel == 0.0f) return;
    const int dir = wheel > 0.0f ? 1 : -1;
    zoom_level = render::apply_melee_zoom(control, zoom_level + dir);
}

void CameraRig::clamp_to_playable() {
    control.focus.x = std::clamp(control.focus.x, playable_x0, playable_x1);
    control.focus.y = std::clamp(control.focus.y, playable_y0, playable_y1);
}

void CameraRig::scroll(const MatchContext& ctx, const render::InputState& in, const Scroll& s, float dt_s) {
    float px = 0, py = 0;
    if (in.key_pan_left) px -= 1;
    if (in.key_pan_right) px += 1;
    if (in.key_pan_down) py -= 1;
    if (in.key_pan_up) py += 1;
    if (in.view_w && in.view_h) {
        if (in.mouse_x <= s.edge) px -= 1;
        else if (in.mouse_x >= float(in.view_w) - s.edge) px += 1;
        if (in.mouse_y <= s.edge) py += 1;
        else if (in.mouse_y >= float(in.view_h) - s.edge && !s.over_bar) py -= 1;
    }
    if (s.locked) px = py = 0.0f;
    if (px == 0.0f && py == 0.0f) return;
    user_scrolled = true;
    control.pan(px * ctx.cfg.pan_speed * dt_s, py * ctx.cfg.pan_speed * dt_s);
    if (has_playable()) clamp_to_playable();
}

void CameraRig::turn(const MatchContext& ctx, const render::InputState& in, bool locked, bool touch, float dt_s) {
    float o = 0;
    if (in.key_orbit_left) o += 1;
    if (in.key_orbit_right) o -= 1;
    if (o != 0.0f && !locked) control.orbit(o * ctx.cfg.orbit_speed * dt_s);
    if (!locked && in.middle_down && (in.mouse_dx != 0.0f || in.mouse_dy != 0.0f)) {
        const float pull = ctx.cfg.pan_mouse * (touch ? 1.0f : drag_factor(player_options()));
        control.pan(-in.mouse_dx * pull, in.mouse_dy * pull);
    }
    if (touch && in.middle_down && has_playable()) clamp_to_playable();
}

void CameraRig::go_to(const MatchContext& ctx, float x, float y, bool smart) {
    const float dx = x - control.focus.x, dy = y - control.focus.y;
    if (smart && dx * dx + dy * dy <= kGlideNear * kGlideNear) {
        glide = Glide{control.focus.x, control.focus.y, x, y, 0.0f};
        return;
    }
    glide.reset();
    control.focus = {x, y, ground_z_at(ctx, x, y)};
}

void CameraRig::glide_on(const render::InputState& in, float dt_s) {
    if (!glide) return;
    if (user_scrolled || in.middle_down || follow.active) return glide.reset();
    glide->at = std::min(1.0f, glide->at + dt_s / kGlideSeconds);
    const float u = glide->at * (2.0f - glide->at);
    control.focus.x = glide->x0 + (glide->x1 - glide->x0) * u;
    control.focus.y = glide->y0 + (glide->y1 - glide->y0) * u;
    if (glide->at >= 1.0f) glide.reset();
}

void CameraRig::hold_in_bounds() {
    const float cam_left = script_limits ? script_limits->x0 : this->cam_left, cam_right = script_limits ? script_limits->x1 : this->cam_right;
    const float cam_bottom = script_limits ? script_limits->y0 : this->cam_bottom;
    if (script_limits) control.focus.y = std::min(control.focus.y, script_limits->y1);
    if (cam_right > cam_left && !OMC_ENV_ONCE("OMC_NO_CAMERA_MARGIN")) {
        static const float kMargin = std::getenv("OMC_CAMERA_MARGIN") ? float(std::atof(std::getenv("OMC_CAMERA_MARGIN"))) : 12.0f;
        const float lo = cam_left + kMargin, hi = cam_right - kMargin;
        if (hi > lo) control.focus.x = std::clamp(control.focus.x, lo, hi);
        else if (script_limits) control.focus.x = (cam_left + cam_right) * 0.5f;
    }
    static const bool kCameraSouthOld = std::getenv("OMC_CAMERA_SOUTH_OLD") != nullptr;
    if (!kCameraSouthOld && cam_bottom > 0.0f) {
        constexpr float kSouthMargin = 4.0f;
        control.focus.y = std::max(control.focus.y, cam_bottom + kSouthMargin);
    }
}

void CameraRig::settle_height(const MatchContext& ctx) {
    if (map_w <= 0.0f || map_h <= 0.0f) return;
    float sum = 0.0f;
    int n = 0;
    if (!smooth_height) {
        control.focus.z = ground_z_at(ctx, control.focus.x, control.focus.y);
    } else if (!air_layer.empty()) {
        control.focus.z = air_z_at(ctx, control.focus.x, control.focus.y);
    } else {
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                sum += ground_z_at(ctx, control.focus.x + float(dx), control.focus.y + float(dy));
                ++n;
            }
        control.focus.z = sum / float(n);
    }
    if (const char* cf = OMC_ENV_ONCE("OMC_CAM_FOCUS")) {
        const float gz = ground_z_at(ctx, control.focus.x, control.focus.y);
        if (cf[0] == 't') {
            static float last_x = -1.0f, last_y = -1.0f;
            if (last_x != control.focus.x || last_y != control.focus.y) {
                std::fprintf(stderr, "camfocus %.3f %.3f layer %.4f ground %.4f\n", control.focus.x, control.focus.y, control.focus.z, gz);
                last_x = control.focus.x;
                last_y = control.focus.y;
            }
        } else if (cf[0] == 'a' && cf[1] == 'd' && cf[2] == 'd' && cf[3] == ':') {
            control.focus.z += float(std::atof(cf + 4));
        } else {
            control.focus.z = gz;
        }
    }
}

bool ScriptFollow::move(const campaign::GroupFollow* asked, const sim::World& world, const std::vector<render::Vec3>& before, float part, float& x,
                        float& y) {
    if (!asked) {
        seq = 0;
        return false;
    }
    double sx = 0.0, sy = 0.0;
    int n = 0;
    const double t = std::clamp(double(part), 0.0, 1.0);
    for (const std::int64_t handle : asked->units) {
        if (handle <= 0 || std::size_t(handle) > world.units().size()) continue;
        const std::size_t id = std::size_t(handle - 1);
        const sim::Unit& u = world.units()[id];
        if (!u.alive) continue;
        const double ux = u.x.to_double(), uy = u.y.to_double();
        const bool known = id < before.size();
        const double px = known ? double(before[id].x) : ux, py = known ? double(before[id].y) : uy;
        sx += px + (ux - px) * t;
        sy += py + (uy - py) * t;
        ++n;
    }
    if (!n) return false;
    const float cx = float(sx / n), cy = float(sy / n);
    if (seq != asked->seq) {
        seq = asked->seq;
        dx = asked->offset ? x - cx : 0.0f;
        dy = asked->offset ? y - cy : 0.0f;
    }
    x = cx + dx;
    y = cy + dy;
    return true;
}

void MeleeGame::update_camera(const render::InputState& in, float dt_s) {
    camera_.smooth_height = mission_view_.hooks.smooth_height;
    MissionCamera& scripted = mission_view_.script_camera;
    const double script_tick = double(world_.tick()) + mission_view_.hooks.room_part;
    if (const campaign::CameraSteps* asked = mission_view_.hooks.camera_steps) scripted.take(*asked, camera_.control, script_tick);
    mission_view_.hooks.camera_steps = nullptr;
    const bool scene = cfg_.mission && (mission_view_.presentation.console_hidden || scripted.gliding());
    if (!scene && player_options().wheel_zoom) camera_.zoom(in.wheel);
    CameraRig::Scroll scroll;
    scroll.edge = player_options().edge_scroll ? edge_margin() : -1e9f;
    scroll.locked = mission_view_.presentation.camera_locked || (scene && mission_view_.presentation.console_hidden);
    if (in.view_w && in.view_h) {
        refresh_hud_layout(in.view_w, in.view_h);
        const ConsolePanel console = console_view();
        scroll.over_bar =
            hud_covers_point(in.view_w, in.view_h, &console, in.mouse_x, in.mouse_y) || hud_buttons_.at(in.mouse_x, in.mouse_y);
    }
    camera_.scroll(ctx_, in, scroll, dt_s);
    if (scene && mission_view_.presentation.console_hidden && !campaign::native_switch("OMC_SCENE_FOLLOW_OLD")) camera_.follow.stop();
    if (camera_.follow.active) {
        float cx = 0.0f, cy = 0.0f;
        if (!selection_centre(cx, cy)) {
            camera_.follow.stop();
        } else if (camera_.follow.update(cx, cy, camera_.control.focus.x, camera_.control.focus.y, dt_s, camera_.user_scrolled)) {
            camera_.control.focus.z = ground_z_at(camera_.control.focus.x, camera_.control.focus.y);
        }
    }
    const campaign::GroupFollow* group = mission_view_.hooks.group_follow ? &*mission_view_.hooks.group_follow : nullptr;
    if (mission_view_.hooks.script_follow.move(group, world_, scene_.prev_pos, float(mission_view_.hooks.room_part), camera_.control.focus.x,
                                               camera_.control.focus.y)) {
        camera_.follow.stop();
        camera_.control.focus.z = ground_z_at(camera_.control.focus.x, camera_.control.focus.y);
    }
    camera_.glide_on(in, dt_s);
    camera_.turn(ctx_, in, scroll.locked, pointer_.touch_on, dt_s);
    scripted.drive(camera_.control, script_tick);
    if (!scene) camera_.hold_in_bounds();
    camera_.settle_height(ctx_);
}

void MeleeGame::aim_script_camera() {
    MissionPresentation& shown = mission_view_.presentation;
    if (mission_view_.hooks.ramps && !campaign::native_switch("OMC_SCENE_RAMP_OLD")) mission_view_.hooks.ramps(mission_view_.hooks.room_now(), shown);
    if (!cfg_.mission || mission_view_.story_view || campaign::native_switch("OMC_CAMERA_FRAME_LATE_OLD")) return;
    MissionCamera& scripted = mission_view_.script_camera;
    const double tick = double(world_.tick()) + mission_view_.hooks.room_part;
    if (const campaign::CameraSteps* asked = mission_view_.hooks.camera_steps) scripted.take(*asked, camera_.control, tick);
    mission_view_.hooks.camera_steps = nullptr;
    if (!scripted.gliding()) return;
    scripted.drive(camera_.control, tick);
    camera_.settle_height(ctx_);
}

std::string MeleeGame::cursor_id(CursorState s) const {
    if (!cat_) return {};
    const char* base = nullptr;
    switch (s) {
        case CursorState::Normal: base = "Arrow"; break;
        case CursorState::TargetNormal: base = "TargetNormal"; break;
        case CursorState::TargetAllied: base = "TargetAllied"; break;
        case CursorState::TargetEnemy: base = "TargetEnemy"; break;
        case CursorState::TargetInvalid: base = "TargetInvalid"; break;
        case CursorState::SelectNormal: base = "SelectNormal"; break;
        case CursorState::SelectAllied: base = "SelectAllied"; break;
        case CursorState::SelectEnemy: base = "SelectEnemy"; break;
        case CursorState::EdgeScrollTop: base = "EdgeScrollTop"; break;
        case CursorState::EdgeScrollBottom: base = "EdgeScrollBottom"; break;
        case CursorState::EdgeScrollLeft: base = "EdgeScrollLeft"; break;
        case CursorState::EdgeScrollRight: base = "EdgeScrollRight"; break;
        case CursorState::EdgeScrollTopLeft: base = "EdgeScrollTopLeft"; break;
        case CursorState::EdgeScrollTopRight: base = "EdgeScrollTopRight"; break;
        case CursorState::EdgeScrollBottomLeft: base = "EdgeScrollBottomLeft"; break;
        case CursorState::EdgeScrollBottomRight: base = "EdgeScrollBottomRight"; break;
    }
    if (!base) return {};
    const int race = human_race();
    const std::string suffixed = std::string(base) + (race == 1 ? "_Prot" : race == 2 ? "_Zerg" : "_Terr");
    if (cat_->find("CCursor", suffixed)) return suffixed;
    if (cat_->find("CCursor", base)) return base;
    return {};
}

void MeleeGame::update_cursor(const render::InputState& in, Control& ctrl) {
    const bool armed = armed_.attack || armed_.patrol || armed_.move || armed_.build ||
                       armed_.refinery || has_pending_ability_cast();
    std::uint32_t over = ctrl.pick_target(world_, ScreenPoint{in.mouse_x, in.mouse_y});
    static const bool kFriendOld = std::getenv("OMC_CURSOR_FRIEND_OLD") != nullptr;
    if (over == sim::kNoTarget && armed && !kFriendOld) {
        const std::uint32_t body = ctrl.body_under(world_, ScreenPoint{in.mouse_x, in.mouse_y});
        if (body != sim::kNoTarget && world_.are_allied(world_.unit(body).player, cfg_.human_player)) over = body;
    }
    const int allegiance = over == sim::kNoTarget || over >= world_.units().size()
                               ? -1
                               : (world_.unit(over).player == cfg_.human_player
                                      ? 0
                                      : (world_.are_allied(world_.unit(over).player, cfg_.human_player) ? 1 : 2));
    if (armed) {
        pointer_.cursor = allegiance == 2   ? CursorState::TargetEnemy
                        : allegiance == 1 ? CursorState::TargetAllied
                        : allegiance == 0 ? CursorState::TargetAllied
                                          : CursorState::TargetNormal;
        return;
    }
    if (in.view_w && in.view_h && player_options().edge_scroll) {
        const bool left = in.mouse_x <= edge_margin();
        const bool right = in.mouse_x >= float(in.view_w) - edge_margin();
        const bool top = in.mouse_y <= edge_margin();
        const bool bottom = in.mouse_y >= float(in.view_h) - edge_margin();
        if (top && left) { pointer_.cursor = CursorState::EdgeScrollTopLeft; return; }
        if (top && right) { pointer_.cursor = CursorState::EdgeScrollTopRight; return; }
        if (bottom && left) { pointer_.cursor = CursorState::EdgeScrollBottomLeft; return; }
        if (bottom && right) { pointer_.cursor = CursorState::EdgeScrollBottomRight; return; }
        if (top) { pointer_.cursor = CursorState::EdgeScrollTop; return; }
        if (bottom) { pointer_.cursor = CursorState::EdgeScrollBottom; return; }
        if (left) { pointer_.cursor = CursorState::EdgeScrollLeft; return; }
        if (right) { pointer_.cursor = CursorState::EdgeScrollRight; return; }
    }
    pointer_.cursor = allegiance == 2   ? CursorState::SelectEnemy
                    : allegiance == 1 ? CursorState::SelectAllied
                    : allegiance == 0 ? CursorState::SelectNormal
                                      : CursorState::Normal;
}

void CameraRig::show_next_town(const MatchContext& ctx) {
    std::vector<uint32_t> halls;
    for (const Unit& u : ctx.world.units())
        if (u.alive && u.player == ctx.cfg.human_player && !u.constructing && !u.flying &&
            (u.attributes & sim::kAttrStructure) != 0 && !u.catalog_id.empty() &&
            is_resource_drop_off(*ctx.cat, u.catalog_id, "Minerals"))
            halls.push_back(u.id);
    if (!halls.empty()) {
        town_camera_next %= halls.size();
        const Unit& h = ctx.world.unit(halls[town_camera_next++]);
        control.focus.x = float(h.x.to_double());
        control.focus.y = float(h.y.to_double());
        control.focus.z = ground_z_at(ctx, control.focus.x, control.focus.y);
    }
}

void CameraRig::bookmark_keys(const MatchContext& ctx, const data::StringTable& hk, const render::InputState& in) {
    for (int k = 0; k < CameraBookmarks::kSlots; ++k) {
        const std::string save = "CameraSave" + std::to_string(k), view = "CameraView" + std::to_string(k);
        if (ui_hotkey_fires(hk, save.c_str(), in)) {
            bookmarks.save(k, CameraPose{control.focus.x, control.focus.y, control.distance});
        } else if (ui_hotkey_fires(hk, view.c_str(), in)) {
            CameraPose pose;
            if (bookmarks.recall(k, pose)) {
                control.focus.x = pose.x;
                control.focus.y = pose.y;
                control.focus.z = ground_z_at(ctx, pose.x, pose.y);
                control.distance = pose.zoom;
            }
        }
    }
}

}

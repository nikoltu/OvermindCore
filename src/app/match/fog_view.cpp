#include "match_internal.hpp"

namespace omc::app {

namespace {

template <int R>
void fog_box_pass(std::uint8_t* fa, std::uint8_t* ta, int W, int H) {
    constexpr int D = 2 * R + 1;
    const int i0 = std::min(R, W), i1 = std::max(i0, W - R);
    for (int y = 0; y < H; ++y) {
        const std::uint8_t* src = fa + std::size_t(y) * std::size_t(W);
        std::uint8_t* dst = ta + std::size_t(y) * std::size_t(W);
        auto edge = [&](int x) {
            const int lo = x - R < 0 ? 0 : x - R, hi = x + R >= W ? W - 1 : x + R;
            int sum = 0;
            for (int k = lo; k <= hi; ++k) sum += src[k];
            dst[x] = std::uint8_t(sum / (hi - lo + 1));
        };
        for (int x = 0; x < i0; ++x) edge(x);
        for (int x = i0; x < i1; ++x) {
            int sum = 0;
            for (int k = -R; k <= R; ++k) sum += src[x + k];
            dst[x] = std::uint8_t(sum / D);
        }
        for (int x = i1; x < W; ++x) edge(x);
    }
    const int j0 = std::min(R, H), j1 = std::max(j0, H - R);
    auto edge_row = [&](int y) {
        const int lo = y - R < 0 ? 0 : y - R, hi = y + R >= H ? H - 1 : y + R;
        const int n = hi - lo + 1;
        std::uint8_t* dst = fa + std::size_t(y) * std::size_t(W);
        for (int x = 0; x < W; ++x) {
            int sum = 0;
            for (int k = lo; k <= hi; ++k) sum += ta[std::size_t(k) * std::size_t(W) + std::size_t(x)];
            dst[x] = std::uint8_t(sum / n);
        }
    };
    for (int y = 0; y < j0; ++y) edge_row(y);
    for (int y = j0; y < j1; ++y) {
        const std::uint8_t* rows[D];
        for (int k = 0; k < D; ++k) rows[k] = ta + std::size_t(y - R + k) * std::size_t(W);
        std::uint8_t* dst = fa + std::size_t(y) * std::size_t(W);
        for (int x = 0; x < W; ++x) {
            int sum = 0;
            for (int k = 0; k < D; ++k) sum += rows[k][x];
            dst[x] = std::uint8_t(sum / D);
        }
    }
    for (int y = j1; y < H; ++y) edge_row(y);
}

constexpr int kFogScale = 2;

}

void FogView::set_terrain_image(const std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || rgba.size() != std::size_t(w) * h * 4) return;
    terrain.assign(std::size_t(w) * h * 3, 0);
    for (std::size_t y = 0; y < h; ++y)
        for (std::size_t x = 0; x < w; ++x) {
            const std::size_t si = ((std::size_t(h) - 1 - y) * w + x) * 4, di = (y * w + x) * 3;
            terrain[di + 0] = rgba[si + 0];
            terrain[di + 1] = rgba[si + 1];
            terrain[di + 2] = rgba[si + 2];
        }
    terrain_authored = true;
    terrain_w = int(w);
    terrain_h = int(h);
    terrain_baked = true;
}

void FogView::ensure_terrain(const MatchContext& ctx) {
    if (terrain_baked) return;
    terrain_baked = true;
    const sim::NavGrid& nav = ctx.world.nav();
    if (!nav.configured()) return;
    const int gw = nav.width(), gh = nav.height();
    if (gw <= 0 || gh <= 0) return;
    std::vector<std::uint8_t> level(std::size_t(gw) * std::size_t(gh), 0);
    std::vector<std::uint8_t> blocked(std::size_t(gw) * std::size_t(gh), 0);
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(gw) + std::size_t(x);
            level[i] = nav.level_cell(x, y);
            blocked[i] = nav.is_blocked_cell(x, y) ? 1 : 0;
        }
    auto cap = [](int n) { return n > 128 ? 128 : (n < 1 ? 1 : n); };
    terrain_w = cap(gw);
    terrain_h = cap(gh);
    terrain =
        hud_bake_minimap_terrain(level, blocked, gw, gh, terrain_w, terrain_h);
    if (terrain.empty()) { terrain_w = terrain_h = 0; }
}

void FogView::lay_terrain(const CameraRig& camera, MinimapBackdrop& backdrop) {
    if (terrain.empty()) return;
    backdrop.terrain = &terrain;
    backdrop.tw = terrain_w;
    backdrop.th = terrain_h;
    if (terrain_authored && !terrain_cropped && camera.has_playable()) {
        terrain_cropped = true;
        const int pw = int(camera.playable_x1 - camera.playable_x0 + 0.5f), ph = int(camera.playable_y1 - camera.playable_y0 + 0.5f);
        if (!OMC_ENV_ONCE("OMC_MINIMAP_TGA_PADDED") && pw > 0 && ph > 0 && (pw < terrain_w || ph < terrain_h) &&
            terrain.size() == std::size_t(terrain_w) * std::size_t(terrain_h) * 3) {
            const int cw = std::min(pw, terrain_w), ch = std::min(ph, terrain_h);
            const int ox = (terrain_w - cw) / 2, oy = (terrain_h - ch) / 2;
            std::vector<std::uint8_t> cut(std::size_t(cw) * std::size_t(ch) * 3);
            for (int y = 0; y < ch; ++y)
                std::memcpy(&cut[std::size_t(y) * std::size_t(cw) * 3],
                            &terrain[(std::size_t(y + oy) * std::size_t(terrain_w) + std::size_t(ox)) * 3], std::size_t(cw) * 3);
            terrain = std::move(cut);
            terrain_w = cw;
            terrain_h = ch;
            backdrop.terrain = &terrain;
            backdrop.tw = terrain_w;
            backdrop.th = terrain_h;
        }
    }
    if (terrain_authored && camera.has_playable()) {
        backdrop.terrain_extent.x0 = camera.playable_x0;
        backdrop.terrain_extent.y0 = camera.playable_y0;
        backdrop.terrain_extent.x1 = camera.playable_x1;
        backdrop.terrain_extent.y1 = camera.playable_y1;
    }
}

std::uint64_t FogView::dims_of(const sim::CreepGrid& live, const sim::VisionGrid& vision) {
    return (std::uint64_t(std::uint32_t(live.width())) << 48) ^ (std::uint64_t(std::uint32_t(live.height())) << 32) ^
           (std::uint64_t(std::uint32_t(vision.width())) << 16) ^ std::uint64_t(std::uint32_t(vision.height()));
}

void FogView::refresh_creep_seen(const MatchContext& ctx) {
    static const bool kOld = std::getenv("OMC_CREEP_FOG_OLD") != nullptr;
    const sim::CreepGrid& live = ctx.world.creep().grid();
    creep_fogged = !kOld && ground_on && !reveal && ctx.cfg.human_player >= 0 && vision.width() > 0 && live.width() > 0 &&
                    live.height() > 0;
    if (!creep_fogged) {
        creep_seen_tick = -1;
        return;
    }
    const std::uint64_t dims = dims_of(live, vision);
    const int w = live.width(), h = live.height();
    if (dims != creep_seen_dims || creep_seen.width() != w || creep_seen.height() != h) {
        creep_seen_dims = dims;
        creep_seen.configure(w, h, live.cell_size(), live.origin_x(), live.origin_y());
        creep_vis_index = creep_vision_index(live, vision);
        creep_seen_tick = -1;
        creep_seen_dirty = true;
    }
    if (creep_seen_tick == std::int64_t(ctx.world.tick())) return;
    creep_seen_tick = std::int64_t(ctx.world.tick());
    const std::vector<std::uint8_t>& lc = live.cells();
    std::vector<std::uint8_t>& sc = creep_seen.cells_mut();
    bool changed = false;
    for (std::size_t i = 0; i < creep_vis_index.size(); ++i) {
        const std::int32_t vi = creep_vis_index[i];
        if (vi < 0) continue;
        if (vision.state(vi & 0xFFFF, vi >> 16) != sim::Visibility::Visible) continue;
        const std::uint8_t v = lc[i] ? 1 : 0;
        if (sc[i] != v) {
            sc[i] = v;
            changed = true;
        }
    }
    if (changed) creep_seen_dirty = true;
}

void FogView::read_creep_colour(const MatchContext& ctx) {
    if (creep_rgb_set || !ctx.store || creep_diffuse.empty()) return;
    creep_rgb_set = true;
    static const char* kRoots[] = {"mods/core.sc2mod/base.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/",
                                   "mods/swarm.sc2mod/base.sc2assets/", "mods/void.sc2mod/base.sc2assets/", ""};
    for (const char* root : kRoots) {
        try {
            const std::vector<std::uint8_t> bytes = ctx.store->read_by_name(std::string(root) + creep_diffuse);
            formats::DdsInfo info;
            const std::vector<std::uint8_t> rgba = formats::dds_decode_rgba(bytes, info);
            if (rgba.size() < 4 || !info.width || !info.height) continue;
            double acc[3] = {0.0, 0.0, 0.0};
            const std::size_t n = rgba.size() / 4;
            for (std::size_t i = 0; i < n; ++i)
                for (int k = 0; k < 3; ++k) acc[k] += rgba[i * 4 + std::size_t(k)];
            for (int k = 0; k < 3; ++k) creep_rgb[k] = std::uint8_t(std::min(255.0, acc[k] / double(n) + 0.5));
            break;
        } catch (...) {
        }
    }
}

void FogView::minimap_content(const MatchContext& ctx, HudContent& content) {
    if (ctx.cfg.human_player < 0) return;
    static const bool kCloakOld = std::getenv("OMC_MINIMAP_CLOAK_OLD") != nullptr;
    if (!kCloakOld && !reveal) {
        content.minimap_hidden.assign(ctx.world.units().size(), 0);
        for (const Unit& u : ctx.world.units()) {
            if (!u.alive || u.player < 0 || u.player == ctx.cfg.human_player || ctx.world.are_allied(u.player, ctx.cfg.human_player)) continue;
            if (!u.cloaked_effective() && !u.burrowed) continue;
            if (ctx.world.revealed_to(ctx.cfg.human_player, u.id)) continue;
            content.minimap_hidden[u.id] = 1;
        }
    }
    for (const auto& kv : snapshots) {
        HudContent::MinimapSnapshot s;
        s.unit = kv.first;
        s.player = kv.second.player;
        s.x = kv.second.x;
        s.y = kv.second.y;
        s.radius = kv.second.minimap_radius;
        content.minimap_snapshots.push_back(s);
    }
    static const bool kCreepOld = std::getenv("OMC_MINIMAP_CREEP_OLD") != nullptr;
    if (kCreepOld) return;
    read_creep_colour(ctx);
    if (creep_rgb[0] == 0 && creep_rgb[1] == 0 && creep_rgb[2] == 0) return;
    const sim::CreepGrid& g = creep_fogged ? creep_seen : ctx.world.creep().grid();
    if (g.width() <= 0 || g.height() <= 0) return;
    content.minimap_creep = &g.cells();
    content.creep_w = g.width();
    content.creep_h = g.height();
    content.creep_x0 = float(g.origin_x().to_double());
    content.creep_y0 = float(g.origin_y().to_double());
    content.creep_cell = float(g.cell_size().to_double());
    for (int k = 0; k < 3; ++k) content.creep_rgb[k] = creep_rgb[k];
    content.creep_alpha = 1.0f;
}

void FogView::set_type(const std::string& id) {
    type = id;
    blend_speed = -1.0f;
}

const render::FogField* FogView::ground(const CameraRig& camera) const {
    const bool bounds_veil = reveal && camera.map_w > 0.0f && camera.map_h > 0.0f;
    return (ground_on || bounds_veil) && ground_field.valid() ? &ground_field : nullptr;
}

void FogView::clear_cells() {
    cells.clear();
    cells_w = cells_h = 0;
}

void FogView::read_look(const MatchContext& ctx) {
    blend_speed = 2.0f;
    hidden_black = false;
    veil_alpha = 165;
    if (ctx.cat) {
        if (auto v = ctx.cat->tag_default_scalar("CFoW", "BlendSpeed"); v && !v->empty())
            blend_speed = float(std::atof(v->c_str()));
        if (auto v = ctx.cat->scalar("CFoW", type, "BlendSpeed"); v && !v->empty())
            blend_speed = float(std::atof(v->c_str()));
        if (auto v = ctx.cat->scalar("CFoW", type, "Color"); v && !v->empty()) {
            const int a = std::atoi(v->c_str());
            veil_alpha = std::uint8_t(a < 0 ? 0 : (a > 255 ? 255 : a));
        }
        if (auto v = ctx.cat->scalar("CFoW", type, "Hidden"); v && !v->empty())
            hidden_black = std::atoi(v->c_str()) != 0;
    }
}

bool FogView::cover_cells(const MatchContext& ctx, const CameraRig& camera, int viewed) {
    const sim::Bounds bounds{sim::Fixed(), sim::Fixed(),
                             sim::Fixed::from_double(camera.map_w), sim::Fixed::from_double(camera.map_h)};
    vision.compute(ctx.world, viewed, sim::Fixed::from_int(10),
                   sim::Fixed::from_int(1), bounds,
                   ctx.world.placement().configured() ? &ctx.world.placement() : nullptr);
    const int fw = vision.width(), fh = vision.height();
    if (fw <= 0 || fh <= 0) { clear_cells(); return false; }
    cells_w = fw;
    cells_h = fh;
    cells.assign(std::size_t(fw) * std::size_t(fh), 0);
    for (int cy = 0; cy < fh; ++cy)
        for (int cx = 0; cx < fw; ++cx)
            cells[std::size_t(cy) * std::size_t(fw) + std::size_t(cx)] =
                reveal ? std::uint8_t(sim::Visibility::Visible) : std::uint8_t(fog_ground_state(int(vision.state(cx, cy)), hidden_black));
    return true;
}

void FogView::blend_cells() {
    const bool snap = blend.size() != cells.size() || blend_speed <= 0.0f || dt_s <= 0.0f;
    if (snap) blend.assign(cells.size(), 0.0f);
    const float max_step = 255.0f * blend_speed * dt_s;
    cell_alpha_.resize(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const int st = int(cells[i]);
        const float target = st == int(sim::Visibility::Explored) ? float(veil_alpha) : float(hud_fog_veil_alpha(st));
        float& cur = blend[i];
        if (snap) cur = target;
        else if (cur < target) cur = std::min(target, cur + max_step);
        else if (cur > target) cur = std::max(target, cur - max_step);
        cell_alpha_[i] = std::uint8_t(cur + 0.5f);
    }
}

void FogView::spread_cells(int w, int h) {
    ground_field.alpha.resize(std::size_t(w) * std::size_t(h));
    for (int cy = 0; cy < cells_h; ++cy)
        for (int cx = 0; cx < cells_w; ++cx) {
            const std::uint8_t a = cell_alpha_[std::size_t(cy) * std::size_t(cells_w) + std::size_t(cx)];
            for (int sy = 0; sy < kFogScale; ++sy) {
                std::uint8_t* row = &ground_field.alpha[std::size_t(cy * kFogScale + sy) * std::size_t(w) + std::size_t(cx * kFogScale)];
                for (int sx = 0; sx < kFogScale; ++sx) row[sx] = a;
            }
        }
}

void FogView::lay_rim(const CameraRig& camera) {
    if (camera.map_w <= 0.0f || camera.map_h <= 0.0f || OMC_ENV_ONCE("OMC_NO_BOUNDS_VEIL")) return;
    const int W = int(ground_field.w), H = int(ground_field.h);
    const float cw = camera.map_w / float(W), ch = camera.map_h / float(H);
    static const float kInset = std::getenv("OMC_BOUNDS_VEIL_INSET") ? float(std::atof(std::getenv("OMC_BOUNDS_VEIL_INSET"))) : 1.5f;
    static bool traced = false;
    if (!traced && OMC_ENV_ONCE("OMC_BOUNDS_VEIL_TRACE")) {
        traced = true;
        std::fprintf(stderr, "[bounds] map %.1f x %.1f playable %.1f %.1f %.1f %.1f inset %.1f\n", double(camera.map_w), double(camera.map_h), double(camera.playable_x0), double(camera.playable_y0),
                     double(camera.playable_x1), double(camera.playable_y1), double(kInset));
    }
    static const char* kRimPlay = std::getenv("OMC_RIM_PLAYABLE");
    float rx0 = kInset, ry0 = kInset, rx1 = camera.map_w - kInset, ry1 = camera.map_h - kInset;
    if (kRimPlay && camera.has_playable()) {
        const float e = float(std::atof(kRimPlay));
        rx0 = camera.playable_x0 - e; ry0 = camera.playable_y0 - e; rx1 = camera.playable_x1 + e; ry1 = camera.playable_y1 + e;
    }
    static std::vector<std::uint8_t> out_x;
    out_x.resize(std::size_t(W));
    for (int x = 0; x < W; ++x) {
        const float wx = (float(x) + 0.5f) * cw;
        out_x[std::size_t(x)] = (wx < rx0 || wx > rx1) ? 255 : 0;
    }
    for (int y = 0; y < H; ++y) {
        const float wy = (float(y) + 0.5f) * ch;
        std::uint8_t* row = &ground_field.alpha[std::size_t(y) * std::size_t(W)];
        if (wy < ry0 || wy > ry1) {
            std::memset(row, 255, std::size_t(W));
            continue;
        }
        const std::uint8_t* mask = out_x.data();
        for (int x = 0; x < W; ++x) row[x] = std::uint8_t(row[x] | mask[x]);
    }
}

void FogView::veil_outside(const MatchContext& ctx, const CameraRig& camera) {
    const char* pv = OMC_ENV_ONCE("OMC_PLAYABLE_VEIL");
    if (!pv || !camera.has_playable() || camera.map_w <= 0.0f || camera.map_h <= 0.0f) return;
    const int W = int(ground_field.w), H = int(ground_field.h);
    const int pa = std::min(255, std::max(0, std::atoi(pv)));
    const float cw = camera.map_w / float(W), ch = camera.map_h / float(H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float wx = (float(x) + 0.5f) * cw, wy = (float(y) + 0.5f) * ch;
            if (wx < camera.playable_x0 || wx > camera.playable_x1 || wy < camera.playable_y0 || wy > camera.playable_y1) {
                static const char* kLow = std::getenv("OMC_PLAYABLE_VEIL_LOW");
                if (kLow && camera.ground_z_at(ctx, wx, wy) >= float(std::atof(kLow))) continue;
                std::uint8_t& a = ground_field.alpha[std::size_t(y) * std::size_t(W) + std::size_t(x)];
                a = std::uint8_t(std::max(int(a), pa));
            }
        }
}

void FogView::veil_pits(const MatchContext& ctx, const CameraRig& camera) {
    const char* pt = OMC_ENV_ONCE("OMC_PIT_VEIL");
    if (!pt || !ctx.world.nav().configured() || !ctx.world.nav().has_levels() || !camera.has_playable() || camera.map_w <= 0.0f || camera.map_h <= 0.0f) return;
    const int W = int(ground_field.w), H = int(ground_field.h);
    const int pa = std::min(255, std::max(0, std::atoi(pt)));
    const sim::NavGrid& nv = ctx.world.nav();
    const float ncell = float(nv.cell_size().to_double());
    int min_in = 255;
    for (int cy = 0; cy < nv.height(); ++cy)
        for (int cx = 0; cx < nv.width(); ++cx) {
            const float wx = (float(cx) + 0.5f) * ncell, wy = (float(cy) + 0.5f) * ncell;
            if (wx > camera.playable_x0 && wx < camera.playable_x1 && wy > camera.playable_y0 && wy < camera.playable_y1) min_in = std::min(min_in, int(nv.level_cell(cx, cy)));
        }
    const float cw = camera.map_w / float(W), ch = camera.map_h / float(H);
    std::size_t veiled = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float wx = (float(x) + 0.5f) * cw, wy = (float(y) + 0.5f) * ch;
            if (wx >= camera.playable_x0 && wx <= camera.playable_x1 && wy >= camera.playable_y0 && wy <= camera.playable_y1) continue;
            if (ncell <= 0.0f || int(nv.level_cell(int(wx / ncell), int(wy / ncell))) >= min_in) continue;
            std::uint8_t& a = ground_field.alpha[std::size_t(y) * std::size_t(W) + std::size_t(x)];
            a = std::uint8_t(std::max(int(a), pa));
            ++veiled;
        }
    static bool told = false;
    if (!told && std::getenv("OMC_BOUNDS_VEIL_TRACE")) {
        told = true;
        std::fprintf(stderr, "[pit] lowest level inside the playable rectangle %d, %zu field cells veiled\n", min_in, veiled);
    }
}

void FogView::veil_levels(const MatchContext& ctx, const CameraRig& camera) {
    const char* lv = OMC_ENV_ONCE("OMC_LEVEL_VEIL");
    if (!lv || !ctx.world.nav().configured() || camera.map_w <= 0.0f || camera.map_h <= 0.0f) return;
    const int W = int(ground_field.w), H = int(ground_field.h);
    int lvl = 0, pa = 0;
    if (std::sscanf(lv, "%d:%d", &lvl, &pa) == 2) {
        pa = std::min(255, std::max(0, pa));
        const sim::NavGrid& nv = ctx.world.nav();
        const float ncell = float(nv.cell_size().to_double());
        const float cw = camera.map_w / float(W), ch = camera.map_h / float(H);
        std::size_t veiled = 0;
        int hist[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float wx = (float(x) + 0.5f) * cw, wy = (float(y) + 0.5f) * ch;
                const int L = ncell > 0.0f ? int(nv.level_cell(int(wx / ncell), int(wy / ncell))) : 0;
                ++hist[std::min(L, 7)];
                if (L > lvl) continue;
                std::uint8_t& a = ground_field.alpha[std::size_t(y) * std::size_t(W) + std::size_t(x)];
                a = std::uint8_t(std::max(int(a), pa));
                ++veiled;
            }
        static bool told = false;
        if (!told && std::getenv("OMC_BOUNDS_VEIL_TRACE")) {
            told = true;
            std::fprintf(stderr, "[level] cells by level %d %d %d %d %d %d %d %d, %zu veiled\n", hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7], veiled);
        }
    }
}

void FogView::veil_ramp(const CameraRig& camera) {
    const char* pr = OMC_ENV_ONCE("OMC_PLAYABLE_RAMP");
    if (!pr || !camera.has_playable() || camera.map_w <= 0.0f || camera.map_h <= 0.0f) return;
    const int W = int(ground_field.w), H = int(ground_field.h);
    float d0 = 0.0f, rr = 1.0f;
    if (std::sscanf(pr, "%f:%f", &d0, &rr) == 2 && rr > 0.0f) {
        const float cw = camera.map_w / float(W), ch = camera.map_h / float(H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float wx = (float(x) + 0.5f) * cw, wy = (float(y) + 0.5f) * ch;
                const float dx = std::max(std::max(camera.playable_x0 - wx, wx - camera.playable_x1), 0.0f);
                const float dy = std::max(std::max(camera.playable_y0 - wy, wy - camera.playable_y1), 0.0f);
                const float d = std::max(dx, dy);
                const int pa = int(255.0f * std::min(1.0f, std::max(0.0f, (d - d0) / rr)) + 0.5f);
                std::uint8_t& a = ground_field.alpha[std::size_t(y) * std::size_t(W) + std::size_t(x)];
                a = std::uint8_t(std::max(int(a), pa));
            }
    }
}

void FogView::update(const MatchContext& ctx, const CameraRig& camera, int viewed) {
    if (camera.map_w <= 0.0f || camera.map_h <= 0.0f) return clear_cells();
    if (blend_speed < 0.0f) read_look(ctx);
    if (!cover_cells(ctx, camera, viewed)) return;
    const int w = cells_w * kFogScale, h = cells_h * kFogScale;
    ground_field.w = std::uint32_t(w);
    ground_field.h = std::uint32_t(h);
    ground_field.world_w = camera.map_w;
    ground_field.world_h = camera.map_h;
    blend_cells();
    const bool extra_veils = OMC_ENV_ONCE("OMC_PLAYABLE_VEIL") || OMC_ENV_ONCE("OMC_PIT_VEIL") || OMC_ENV_ONCE("OMC_LEVEL_VEIL") ||
                             OMC_ENV_ONCE("OMC_PLAYABLE_RAMP") || OMC_ENV_ONCE("OMC_FOG_FIELD_UNCACHED");
    const float key[6] = {camera.map_w, camera.map_h, camera.playable_x0, camera.playable_y0, camera.playable_x1, camera.playable_y1};
    if (!extra_veils && field_ready_ && last_w_ == w && last_h_ == h && ground_field.alpha.size() == std::size_t(w) * std::size_t(h) &&
        std::equal(key, key + 6, last_key_) && last_alpha_ == cell_alpha_)
        return;
    field_ready_ = false;
    spread_cells(w, h);
    static const bool kRimBlurred = std::getenv("OMC_BOUNDS_VEIL_BLURRED") != nullptr;
    if (kRimBlurred) lay_rim(camera);
    veil_outside(ctx, camera);
    veil_pits(ctx, camera);
    veil_levels(ctx, camera);
    veil_ramp(camera);
    static std::vector<std::uint8_t> tmp;
    tmp.resize(ground_field.alpha.size());
    fog_box_pass<2>(ground_field.alpha.data(), tmp.data(), w, h);
    fog_box_pass<1>(ground_field.alpha.data(), tmp.data(), w, h);
    if (!kRimBlurred) lay_rim(camera);
    last_alpha_ = cell_alpha_;
    field_ready_ = true;
    last_w_ = w;
    last_h_ = h;
    std::copy(key, key + 6, last_key_);
}

}

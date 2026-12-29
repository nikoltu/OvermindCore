#include "match_internal.hpp"

namespace omc::app {

namespace {

constexpr int kVeilStep = 6;

struct VeilMask {
    int w = 0, h = 0;
    std::vector<std::uint8_t> own;
    bool at(int bx, int by) const { return own[std::size_t(by / kVeilStep) * std::size_t(w) + std::size_t(bx / kVeilStep)] != 0; }
};

inline void alpha_over_px(uint8_t* b, const uint8_t* t) {
    const uint8_t ta = t[3];
    if (ta == 0) return;
    if (ta == 255) {
        b[0] = t[0];
        b[1] = t[1];
        b[2] = t[2];
        b[3] = 255;
        return;
    }
    float a = ta / 255.0f;
    for (int c = 0; c < 3; ++c)
        b[c] = uint8_t(float(t[c]) * a + float(b[c]) * (1.0f - a) + 0.5f);
    b[3] = uint8_t(std::min(255.0f, float(ta) + float(b[3]) * (1.0f - a) + 0.5f));
}

void alpha_over(std::vector<uint8_t>& base, const std::vector<uint8_t>& top, size_t begin = 0, size_t end = SIZE_MAX) {
    const size_t n = std::min(std::min(base.size(), top.size()), end);
    uint8_t* const b = base.data();
    const uint8_t* const t = top.data();
    size_t i = begin;
    while (i + 15 < n) {
        const uint8_t a0 = t[i + 3], a1 = t[i + 7], a2 = t[i + 11], a3 = t[i + 15];
        if ((a0 | a1 | a2 | a3) == 0) {
            i += 16;
            continue;
        }
        if ((a0 & a1 & a2 & a3) == 255) {
            std::memcpy(b + i, t + i, 16);
            i += 16;
            continue;
        }
        for (int k = 0; k < 4; ++k, i += 4) alpha_over_px(b + i, t + i);
    }
    for (; i + 3 < n; i += 4) alpha_over_px(b + i, t + i);
}

struct ScreenBox {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    bool any = false;
};

ScreenBox unit_box(const MatchContext& ctx, const HudPass& pass, const render::Mat4& mvp, const sim::Unit& u) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    auto project = [&](float x, float y, float z, float& sx, float& sy) -> bool {
        const float cx = mvp.m[0] * x + mvp.m[4] * y + mvp.m[8] * z + mvp.m[12];
        const float cy = mvp.m[1] * x + mvp.m[5] * y + mvp.m[9] * z + mvp.m[13];
        const float cw = mvp.m[3] * x + mvp.m[7] * y + mvp.m[11] * z + mvp.m[15];
        if (cw <= 1e-6f) return false;
        sx = (cx / cw * 0.5f + 0.5f) * float(view_w);
        sy = (cy / cw * 0.5f + 0.5f) * float(view_h);
        return true;
    };
    const float ux = float(u.x.to_double()), uy = float(u.y.to_double());
    const float uz = pass.camera.ground_z_at(ctx, ux, uy);
    const formats::Model* m =
        (u.id < pass.driver.actors.size()) ? pass.driver.actors[u.id].model : nullptr;
    float lo[3], hi[3];
    if (m) {
        for (int k = 0; k < 3; ++k) { lo[k] = m->bounds_min[k]; hi[k] = m->bounds_max[k]; }
    } else {
        const float r = float(u.radius.to_double());
        lo[0] = lo[1] = -r; hi[0] = hi[1] = r;
        lo[2] = 0.0f; hi[2] = r;
    }
    ScreenBox box;
    for (int c = 0; c < 8; ++c) {
        const float px = ux + ((c & 1) ? hi[0] : lo[0]);
        const float py = uy + ((c & 2) ? hi[1] : lo[1]);
        const float pz = uz + ((c & 4) ? hi[2] : lo[2]);
        float sx, sy;
        if (!project(px, py, pz, sx, sy)) continue;
        box.any = true;
        if (sx < box.x0) box.x0 = sx;
        if (sy < box.y0) box.y0 = sy;
        if (sx > box.x1) box.x1 = sx;
        if (sy > box.y1) box.y1 = sy;
    }
    return box;
}

VeilMask own_mask(const MatchContext& ctx, const HudPass& pass) {
    VeilMask mask;
    mask.w = (int(pass.pen.view_w) + kVeilStep - 1) / kVeilStep;
    mask.h = (int(pass.pen.view_h) + kVeilStep - 1) / kVeilStep;
    mask.own.assign(std::size_t(mask.w) * std::size_t(mask.h), 0);
    const render::Mat4 mvp = pass.camera.control.view_proj(float(pass.pen.view_w) / float(pass.pen.view_h));
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.player != pass.viewed) continue;
        const ScreenBox box = unit_box(ctx, pass, mvp, u);
        if (!box.any) continue;
        const int bx0 = std::max(0, int(box.x0) / kVeilStep), bx1 = std::min(mask.w - 1, int(box.x1) / kVeilStep);
        const int by0 = std::max(0, int(box.y0) / kVeilStep), by1 = std::min(mask.h - 1, int(box.y1) / kVeilStep);
        for (int by = by0; by <= by1; ++by)
            for (int bx = bx0; bx <= bx1; ++bx) mask.own[std::size_t(by) * std::size_t(mask.w) + std::size_t(bx)] = 1;
    }
    return mask;
}

}

bool HudView::veiled(const MatchContext& ctx, const HudPass& pass) {
    return !pass.fog.ground_on && !pass.fog.reveal && ctx.cfg.human_player >= 0 && pass.camera.map_w > 0.0f && pass.camera.map_h > 0.0f &&
           !pass.fog.cells.empty();
}

void HudView::draw_veil(const MatchContext& ctx, HudPass& pass, const Control& ctrl) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    const VeilMask mask = own_mask(ctx, pass);
    for (int by = 0; by < int(view_h); by += kVeilStep)
        for (int bx = 0; bx < int(view_w); bx += kVeilStep) {
            if (mask.at(bx, by)) continue;
            sim::Fixed wx, wy;
            std::uint8_t a = 0;
            if (ctrl.ground_point(ctx.world,
                                   ScreenPoint{float(bx) + 0.5f * kVeilStep, float(by) + 0.5f * kVeilStep}, wx,
                                   wy)) {
                switch (pass.fog.vision.state_at(wx, wy)) {
                    case sim::Visibility::Hidden: a = 200; break;
                    case sim::Visibility::Explored: a = 96; break;
                    case sim::Visibility::Visible: a = 0; break;
                }
            }
            if (a == 0) continue;
            const int x1 = (bx + kVeilStep < int(view_w)) ? bx + kVeilStep : int(view_w);
            const int y1 = (by + kVeilStep < int(view_h)) ? by + kVeilStep : int(view_h);
            for (int y = by; y < y1; ++y) {
                std::uint8_t* px = out.data() + (std::size_t(y) * view_w + bx) * 4;
                for (int x = bx; x < x1; ++x) {
                    px[0] = 0;
                    px[1] = 0;
                    px[2] = 0;
                    px[3] = a;
                    px += 4;
                }
            }
        }
}

void HudView::compose_banded(HudPass& pass) const {
    OMC_PROF_SCOPE("ov.alpha_over");
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    const std::size_t stride = std::size_t(view_w) * 4;
    core::par_rows(0, int(view_h), (long long)(view_w) * view_h, [&](int a, int b) {
        for (int y = a; y < b; ++y) {
            std::uint8_t* row = out.data() + std::size_t(y) * stride;
            std::memset(row, 0, stride);
            if (pass.tiled) status_over(row, y, int(view_w));
            else if (y >= status_y0_ && y <= status_y1_) hud_blit::over(row, status_px_.data() + std::size_t(y) * stride, view_w);
            if (std::size_t(y) >= frame_.spans().size()) continue;
            const HudSpan& s = frame_.spans()[std::size_t(y)];
            if (!s.empty()) hud_blit::over(row + std::size_t(s.x0) * 4, frame_.pixels().data() + std::size_t(y) * stride + std::size_t(s.x0) * 4, std::size_t(s.x1 - s.x0));
        }
    });
}

void HudView::compose_status(HudPass& pass) const {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    if (pass.tiled)
        for (int y = 0; y < int(view_h); ++y) status_over(out.data() + std::size_t(y) * view_w * 4, y, int(view_w));
    else if (status_y0_ <= status_y1_)
        alpha_over(out, status_px_, std::size_t(status_y0_) * std::size_t(view_w) * 4, std::size_t(status_y1_ + 1) * std::size_t(view_w) * 4);
}

void HudView::compose_frame(HudPass& pass) const {
    const std::uint32_t view_w = pass.pen.view_w;
    std::vector<std::uint8_t>& out = pass.pen.out;
    for (std::size_t y = 0; y < frame_.spans().size(); ++y) {
        const HudSpan& s = frame_.spans()[y];
        if (!s.empty())
            alpha_over(out, frame_.pixels(), (y * std::size_t(view_w) + std::size_t(s.x0)) * 4,
                       (y * std::size_t(view_w) + std::size_t(s.x1)) * 4);
    }
}

}

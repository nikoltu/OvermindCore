#include "match_internal.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

namespace {

struct GroundPen {
    const MatchContext& ctx;
    const HudPass& pass;
    const Control& ctrl;
    std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    void put(int x, int y, int r, int g, int b, int a) const {
        if (x < 0 || y < 0 || x >= int(view_w) || y >= int(view_h)) return;
        if (hud_covers_point(view_w, view_h, &pass.console, float(x), float(y))) return;
        std::size_t i = (std::size_t(y) * view_w + x) * 4;
        out[i] = std::uint8_t(r); out[i + 1] = std::uint8_t(g);
        out[i + 2] = std::uint8_t(b); out[i + 3] = std::uint8_t(a);
    }
    bool project(float x, float y, int& sx, int& sy) const {
        float px = 0.0f, py = 0.0f;
        if (!ctrl.project_on_ground(x, y, px, py)) return false;
        sx = int(px);
        sy = int(py);
        return true;
    }
    void line(int x0, int y0, int x1, int y1, int r, int g, int b, int a) const {
        int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
        int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
        for (int guard = 0; guard < 4000; ++guard) {
            put(x0, y0, r, g, b, a);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    void marker(int cx, int cy, int r, int g, int b) const {
        for (int k = -5; k <= 5; ++k) {
            put(cx + k, cy, r, g, b, 235); put(cx, cy + k, r, g, b, 235);
            put(cx + k, cy + (5 - std::abs(k)), r, g, b, 200);
            put(cx + k, cy - (5 - std::abs(k)), r, g, b, 200);
        }
    }
    void cell(const int q[4][2], const std::array<int, 3>& c) const;
    bool cells(const std::vector<std::pair<int, int>>& at, float wx, float wy, bool per_cell) const;
    void circle(float wx, float wy, float rad, const std::array<int, 3>& c) const;
    void textured(const IconAtlas::Icon& ic, const int from[2], const int to[2], double seg_len, const int tint[3]) const;
};

void GroundPen::cell(const int q[4][2], const std::array<int, 3>& c) const {
    int miny = q[0][1], maxy = q[0][1];
    for (int k = 1; k < 4; ++k) {
        if (q[k][1] < miny) miny = q[k][1];
        if (q[k][1] > maxy) maxy = q[k][1];
    }
    for (int y = miny; y <= maxy; ++y) {
        int xs = 1 << 30, xe = -(1 << 30);
        for (int k = 0; k < 4; ++k) {
            const int k2 = (k + 1) % 4;
            const int ay = q[k][1], by = q[k2][1];
            if ((y < ay && y < by) || (y > ay && y > by) || ay == by) continue;
            const float t = float(y - ay) / float(by - ay);
            const int x = int(float(q[k][0]) + t * float(q[k2][0] - q[k][0]));
            if (x < xs) xs = x;
            if (x > xe) xe = x;
        }
        for (int x = xs; x <= xe; ++x) put(x, y, c[0], c[1], c[2], 70);
    }
    for (int k = 0; k < 4; ++k)
        line(q[k][0], q[k][1], q[(k + 1) % 4][0], q[(k + 1) % 4][1], c[0], c[1], c[2], 255);
}

bool GroundPen::cells(const std::vector<std::pair<int, int>>& at, float wx, float wy, bool per_cell) const {
    bool drew = false;
    const float ox = std::floor(wx), oy = std::floor(wy);
    for (std::size_t ck = 0; ck < at.size(); ++ck) {
        const std::pair<int, int>& c = at[ck];
        const bool cell_green = per_cell ? pass.armed.ghost.cell_ok[ck] != 0 : pass.armed.site_ok;
        int q[4][2];
        bool ok = true;
        const float x0 = ox + float(c.first), y0 = oy + float(c.second);
        const float corner[4][2] = {{x0, y0}, {x0 + 1, y0}, {x0 + 1, y0 + 1}, {x0, y0 + 1}};
        for (int k = 0; k < 4 && ok; ++k)
            ok = project(corner[k][0], corner[k][1], q[k][0], q[k][1]);
        if (!ok) continue;
        cell(q, grid_colour(cell_green));
        drew = true;
    }
    return drew;
}

void GroundPen::circle(float wx, float wy, float rad, const std::array<int, 3>& c) const {
    int cx, cy, ex, ey;
    if (project(wx, wy, cx, cy) && project(wx + (rad > 0 ? rad : 1.0f), wy, ex, ey)) {
        int pr = std::abs(ex - cx);
        pr = pr < 8 ? 8 : (pr > 90 ? 90 : pr);
        for (int y = cy - pr; y <= cy + pr; ++y)
            for (int x = cx - pr; x <= cx + pr; ++x) put(x, y, c[0], c[1], c[2], 70);
        for (int t = 0; t < 2; ++t) {
            for (int x = cx - pr; x <= cx + pr; ++x) { put(x, cy - pr + t, c[0], c[1], c[2], 255); put(x, cy + pr - t, c[0], c[1], c[2], 255); }
            for (int y = cy - pr; y <= cy + pr; ++y) { put(cx - pr + t, y, c[0], c[1], c[2], 255); put(cx + pr - t, y, c[0], c[1], c[2], 255); }
        }
    }
}

void GroundPen::textured(const IconAtlas::Icon& ic, const int from[2], const int to[2], double seg_len, const int tint[3]) const {
    const int ux = from[0], uy = from[1], tx = to[0], ty = to[1];
    const double dxn = double(tx - ux) / seg_len, dyn = double(ty - uy) / seg_len;
    const double half = 2.0, tile = 26.0, strength = 0.6;
    const int bx0 = std::max(0, std::min(ux, tx) - 3), bx1 = std::min(int(view_w) - 1, std::max(ux, tx) + 3);
    const int by0 = std::max(0, std::min(uy, ty) - 3), by1 = std::min(int(view_h) - 1, std::max(uy, ty) + 3);
    for (int y = by0; y <= by1; ++y)
        for (int x = bx0; x <= bx1; ++x) {
            const double px_ = double(x - ux), py_ = double(y - uy);
            const double along = px_ * dxn + py_ * dyn, across = -px_ * dyn + py_ * dxn;
            if (along < 0.0 || along > seg_len || across < -half || across >= half) continue;
            const int sx = std::min(int(ic.w) - 1, int((across + half) / (2.0 * half) * double(ic.w)));
            const double v = std::fmod(seg_len - along, tile) / tile;
            const int sy = std::min(int(ic.h) - 1, int(v * double(ic.h)));
            const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
            const double a = strength * double(ic.rgba[si + 3]) / 255.0;
            if (a <= 0.0) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            if (out[di + 3] == 0) {
                for (int k = 0; k < 3; ++k)
                    out[di + k] = std::uint8_t(std::min(255.0, double(ic.rgba[si + k]) / 255.0 * double(tint[k])) + 0.5);
                out[di + 3] = std::uint8_t(a * 255.0 + 0.5);
                continue;
            }
            for (int k = 0; k < 3; ++k) {
                const double src = double(ic.rgba[si + k]) / 255.0 * double(tint[k]);
                out[di + k] = std::uint8_t(std::min(255.0, src * a + double(out[di + k])) + 0.5);
            }
            out[di + 3] = std::uint8_t(std::max(double(out[di + 3]), a * 255.0));
        }
}

void draw_orders(const GroundPen& pen) {
    const MatchContext& ctx = pen.ctx;
    for (std::uint32_t id : ctx.selection) {
        if (id >= ctx.world.units().size()) continue;
        const sim::Unit& u = ctx.world.unit(id);
        if (!u.alive || u.player != ctx.cfg.human_player || u.orders.empty()) continue;
        const sim::Order& o = u.orders.front();
        if (o.type != sim::OrderType::Move && o.type != sim::OrderType::AttackMove) continue;
        int ux, uy, tx, ty;
        if (pen.project(float(u.x.to_double()), float(u.y.to_double()), ux, uy) &&
            pen.project(float(o.tx.to_double()), float(o.ty.to_double()), tx, ty)) {
            const bool atk = o.type == sim::OrderType::AttackMove;
            const int r = atk ? 230 : 90, g = atk ? 90 : 210, b = atk ? 70 : 90;
            pen.line(ux, uy, tx, ty, r, g, b, 170);
            pen.marker(tx, ty, r, g, b);
        }
    }
}

void draw_rallies(const GroundPen& pen, IconAtlas& icons) {
    const MatchContext& ctx = pen.ctx;
    for (std::uint32_t id : ctx.selection) {
        if (id >= ctx.world.units().size()) continue;
        const sim::Unit& u = ctx.world.unit(id);
        if (!u.alive || u.player != ctx.cfg.human_player) continue;
        for (const sim::SetDown::Leg& leg : sim::SetDown::rally_legs(u)) {
            int ux, uy, tx, ty;
            if (!pen.project(float(leg.x0.to_double()), float(leg.y0.to_double()), ux, uy)) continue;
            if (!pen.project(float(leg.x1.to_double()), float(leg.y1.to_double()), tx, ty))
                continue;
            int rr = 200, rg = 200, rb = 200;
            const std::string ab = ctx.cat->unit_rally_ability(u.catalog_id);
            if (!ab.empty())
                if (auto col = ctx.cat->ability_rally_color(ab)) {
                    rr = (*col)[0]; rg = (*col)[1]; rb = (*col)[2];
                }
            const IconAtlas::Icon* wpl = (ctx.store && !OMC_ENV_ONCE("OMC_RALLY_LINE_PLAIN")) ? &icons.get(*ctx.store, "Assets/Textures/waypointline.dds") : nullptr;
            const double seg_len = std::hypot(double(tx - ux), double(ty - uy));
            const int from[2] = {ux, uy}, to[2] = {tx, ty}, tint[3] = {rr, rg, rb};
            if (wpl && wpl->ok() && seg_len > 1.0) pen.textured(*wpl, from, to, seg_len, tint);
            else pen.line(ux, uy, tx, ty, rr, rg, rb, 170);
            if (OMC_ENV_ONCE("OMC_RALLY_LINE_PLAIN")) pen.marker(tx, ty, rr, rg, rb);
        }
    }
}

}

std::vector<HudView::HarvestSpot> HudView::harvest_spots(const MatchContext& ctx, const HudPass& pass, const Control& ctrl) {
    std::vector<HarvestSpot> spots;
    std::vector<int> assigned(ctx.world.units().size(), 0);
    for (const sim::Unit& u : ctx.world.units())
        if (u.alive && u.player >= 0 && u.gather_target != sim::kNoTarget &&
            u.gather_target < assigned.size())
            assigned[u.gather_target]++;
    auto proj = [&](const sim::Unit& n, int& sx, int& sy) -> bool {
        const float x = float(n.x.to_double()), y = float(n.y.to_double());
        const formats::Model* nm =
            (n.id < pass.driver.actors.size()) ? pass.driver.actors[n.id].model : nullptr;
        const float top = nm ? nm->bounds_max[2] * unit_draw_scale(ctx.cat, n.catalog_id)[2] : float(n.radius.to_double());
        float px = 0.0f, py = 0.0f;
        if (!ctrl.project(x, y, ctrl.ground_z(x, y) + top, px, py)) return false;
        sx = int(px);
        sy = int(py);
        return true;
    };
    for (std::size_t pli = 0; pli < pass.layout.players.size(); ++pli) {
        const MeleePlayerLayout& pl = pass.layout.players[pli];
        if (ctx.cfg.human_player >= 0 && int(pli) != ctx.cfg.human_player) continue;
        int total = 0, best_sx = 0, best_sy = 1 << 30, live_patches = 0;
        for (std::uint32_t nid : pl.minerals) {
            if (nid >= ctx.world.units().size() || !ctx.world.unit(nid).alive) continue;
            ++live_patches;
            total += assigned[nid];
            int sx, sy;
            if (proj(ctx.world.unit(nid), sx, sy) && sy < best_sy) { best_sy = sy; best_sx = sx; }
        }
        if (live_patches > 0 && best_sy < (1 << 30)) {
            int hx = best_sx, hy = best_sy;
            if (pl.town_hall < ctx.world.units().size() && ctx.world.unit(pl.town_hall).alive) {
                int sx, sy;
                if (proj(ctx.world.unit(pl.town_hall), sx, sy)) { hx = sx; hy = sy; }
            }
            spots.push_back({hx, hy, total, live_patches * 2, 0});
        }
        for (std::uint32_t gid : pl.geysers) {
            if (gid >= ctx.world.units().size() || !ctx.world.unit(gid).alive) continue;
            const sim::Unit& g = ctx.world.unit(gid);
            bool extractor = false;
            for (const sim::Unit& s : ctx.world.units())
                if (s.alive && s.player >= 0 && s.speed.raw() == 0) {
                    const sim::Fixed dx = s.x - g.x, dy = s.y - g.y;
                    if ((dx * dx + dy * dy).to_double() < 1.0) { extractor = true; break; }
                }
            if (!extractor) continue;
            int sx, sy;
            if (proj(g, sx, sy)) spots.push_back({sx, sy, assigned[gid], 3, 1});
        }
    }
    return spots;
}

void HudView::draw_placement(const MatchContext& ctx, HudPass& pass, const Control& ctrl) {
    const ArmedCommand& armed = pass.armed;
    if (!armed.build && !armed.refinery && !armed.ghost.active) return;
    const GroundPen pen{ctx, pass, ctrl};
    const float wx = armed.ghost.active ? armed.ghost.x : float(armed.site_x.to_double());
    const float wy = armed.ghost.active ? armed.ghost.y : float(armed.site_y.to_double());
    std::vector<std::pair<int, int>> cells;
    if (ctx.cat && !armed.proto.catalog_id.empty() && !armed.ghost.active)
        cells = ctx.cat->unit_pathing_footprint_offsets(armed.proto.catalog_id);
    const bool per_cell = armed.ghost.active && !armed.ghost.cells.empty();
    if (per_cell) {
        cells.clear();
        for (const std::pair<int, int>& c : armed.ghost.cells)
            cells.emplace_back(c.first - int(std::floor(wx)), c.second - int(std::floor(wy)));
    }
    if (!cells.empty() && pen.cells(cells, wx, wy, per_cell)) return;
    pen.circle(wx, wy, float(armed.proto.radius.to_double()), grid_colour(armed.site_ok));
}

void HudView::draw_paths_old(const MatchContext& ctx, HudPass& pass, const Control& ctrl) {
    const GroundPen pen{ctx, pass, ctrl};
    draw_orders(pen);
    if (ctx.cat) draw_rallies(pen, icons);
}

}

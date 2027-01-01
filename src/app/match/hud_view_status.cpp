#include "match_internal.hpp"

namespace omc::app {

namespace {

bool prep_uncached() {
    static const bool on = std::getenv("OMC_STATUS_PREP_UNCACHED") != nullptr;
    return on;
}

bool anchor_bounds() {
    return prep_uncached() ? std::getenv("OMC_STATUS_ANCHOR_BOUNDS") != nullptr : OMC_ENV_ONCE("OMC_STATUS_ANCHOR_BOUNDS") != nullptr;
}

bool anchor_trace() {
    return prep_uncached() ? std::getenv("OMC_STATUS_ANCHOR_TRACE") != nullptr : OMC_ENV_ONCE("OMC_STATUS_ANCHOR_TRACE") != nullptr;
}

bool bar_by_radius() {
    return prep_uncached() ? std::getenv("OMC_BAR_WIDTH_BY_RADIUS") != nullptr : OMC_ENV_ONCE("OMC_BAR_WIDTH_BY_RADIUS") != nullptr;
}

float display_height(const MatchContext& ctx, std::unordered_map<std::string, float>& known, const std::string& id) {
    if (prep_uncached()) return ctx.cat->unit_display_height(id);
    auto hit = known.find(id);
    if (hit == known.end()) hit = known.emplace(id, ctx.cat->unit_display_height(id)).first;
    return hit->second;
}

void advance_trail(float cur, float dt, float& shown, float& rate) {
    if (shown < 0.0f || cur >= shown) { shown = cur; rate = 0.0f; return; }
    const float want = (shown - cur) / 1.0f;
    if (want > rate) rate = want;
    shown -= rate * dt;
    if (shown <= cur) { shown = cur; rate = 0.0f; }
}

}

float HudView::overhead_top(const MatchContext& ctx, const std::string& type, const formats::Model& m, float top) {
    auto it = ref_z_.find(model_cache_key(&m));
    if (it == ref_z_.end()) {
        float z = -1.0f;
        render::Mat4 att;
        const int sseq = render::select_sequence(m, {"Stand"}, 0);
        if (render::attachment_index(m, "Ref_Overhead") >= 0 &&
            render::attachment_transform(m, "Ref_Overhead", std::uint32_t(sseq < 0 ? 0 : sseq), 0.0f, att))
            z = att.m[14];
        if (anchor_trace()) {
            std::fprintf(stderr, "[statusanchor] ref_z=%.3f bounds_top=%.3f scale=%.3f %s\n", double(z),
                         double(m.bounds_max[2]), double(unit_draw_scale(ctx.cat, type)[2]), m.name.c_str());
            for (const auto& a : m.attachments) {
                render::Mat4 t;
                if (render::attachment_transform(m, a.name, std::uint32_t(sseq < 0 ? 0 : sseq), 0.0f, t))
                    std::fprintf(stderr, "[statusanchor]   %s z=%.3f\n", a.name.c_str(), double(t.m[14]));
            }
        }
        it = ref_z_.emplace(model_cache_key(&m), z).first;
    }
    return it->second > 0.0f ? it->second : top;
}

float HudView::bar_offset(const MatchContext& ctx, const std::string& type) {
    auto it = bar_offsets_.find(type);
    if (it == bar_offsets_.end())
        it = bar_offsets_.emplace(type, float(ctx.cat->scalar_num("CActorUnit", type, "BarOffset").value_or(100.0))).first;
    return it->second;
}

float HudView::bar_width(const MatchContext& ctx, const std::string& type) {
    auto it = bar_widths_.find(type);
    if (it == bar_widths_.end())
        it = bar_widths_.emplace(type, float(ctx.cat->scalar_num("CActorUnit", type, "BarWidth").value_or(60.0))).first;
    return it->second;
}

std::uint8_t HudView::bar_rows_off(const MatchContext& ctx, const std::string& type) {
    auto it = bar_rows_off_.find(type);
    if (it != bar_rows_off_.end()) return it->second;
    std::uint8_t off = 0;
    if (ctx.cat->find("CActorUnit", type))
        for (const core::XmlNode& n : ctx.cat->resolved("CActorUnit", type)) {
            if (n.name != "StatusBarFlags") continue;
            const std::string idx = n.attr_or("index", "");
            const std::uint8_t bit = idx == "Shields" ? render::UnitOverlay::kRowShields
                                   : idx == "Life" ? render::UnitOverlay::kRowLife
                                   : idx == "Energy" ? render::UnitOverlay::kRowEnergy
                                   : idx == "Progress" ? render::UnitOverlay::kRowProgress
                                   : idx == "Cargo" ? render::UnitOverlay::kRowCargo : std::uint8_t(0);
            if (n.attr_or("value", "1") == "0") off = std::uint8_t(off | bit);
            else off = std::uint8_t(off & ~bit);
        }
    return bar_rows_off_.emplace(type, off).first->second;
}

HudView::StatusRows HudView::status_rows(const MatchContext& ctx, const HudPass& pass,
                                         std::unordered_map<std::string, float>& display_heights) {
    const std::size_t count = ctx.world.units().size();
    StatusRows rows;
    rows.anchor_z.assign(count, 0.0f);
    rows.bar_w.assign(count, 0.0f);
    rows.bar_off.assign(count, 0.0f);
    rows.rows_off.assign(count, 0);
    const bool bar_offset_rule = ctx.cat && !OMC_ENV_ONCE("OMC_STATUS_ANCHOR_OVERHEAD");
    static const bool kAirOrigin = std::getenv("OMC_STATUS_AIR_ON_GROUND") == nullptr;
    static const bool kBarFlagsOld = std::getenv("OMC_STATUS_BAR_FLAGS_OLD") != nullptr;
    const auto height_of = [&](const std::string& id) { return display_height(ctx, display_heights, id); };
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive) continue;
        const float ux = float(u.x.to_double()), uy = float(u.y.to_double());
        const formats::Model* m = (u.id < pass.driver.actors.size()) ? pass.driver.actors[u.id].model : nullptr;
        float top = m ? m->bounds_max[2] : float(u.radius.to_double());
        if (m && !anchor_bounds()) top = overhead_top(ctx, u.catalog_id, *m, top);
        rows.anchor_z[u.id] = pass.camera.ground_z_at(ctx, ux, uy) + (m ? top * unit_draw_scale(ctx.cat, u.catalog_id)[2] : top);
        if (bar_offset_rule) {
            rows.bar_off[u.id] = bar_offset(ctx, u.catalog_id);
            rows.anchor_z[u.id] = pass.camera.ground_z_at(ctx, ux, uy);
            float dh = kAirOrigin ? height_of(u.catalog_id) : 0.0f;
            if (kAirOrigin && u.flying && dh <= 0.0f) {
                const float fh = height_of(u.catalog_id + "Flying");
                dh = fh > 0.0f ? fh : 3.25f;
            }
            if (dh > 0.0f) rows.anchor_z[u.id] = pass.camera.air_z_at(ctx, ux, uy) + dh;
        }
        if (ctx.cat && !bar_by_radius()) rows.bar_w[u.id] = bar_width(ctx, u.catalog_id) * float(pass.pen.view_h) / 900.0f;
        if (ctx.cat && !kBarFlagsOld && !u.catalog_id.empty()) rows.rows_off[u.id] = bar_rows_off(ctx, u.catalog_id);
        if (anchor_trace() && u.player == pass.viewed && u.cargo_space > 0 &&
            std::find(traced_bodies_.begin(), traced_bodies_.end(), u.id) == traced_bodies_.end()) {
            traced_bodies_.push_back(u.id);
            std::fprintf(stderr,"[statusbody] %s radius=%.3f bar_w=%.1f\n", u.catalog_id.c_str(), u.radius.to_double(), double(rows.bar_w[u.id]));
        }
    }
    return rows;
}

void HudView::check_cargo(const MatchContext& ctx, const HudPass& pass, StatusRows& rows) {
    rows.cargo_ok.assign(ctx.world.units().size(), 1);
    if (!ctx.cat || OMC_ENV_ONCE("OMC_CARGO_ROW_ALWAYS")) return;
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.cargo_space <= 0 || u.catalog_id.empty()) continue;
        auto it = load_requirements_.find(u.catalog_id);
        if (it == load_requirements_.end()) {
            std::string req;
            for (const std::string& ab : ctx.cat->array_links("CUnit", u.catalog_id, "AbilArray")) {
                const data::Catalog::Entry* e = ab.empty() ? nullptr : ctx.cat->find("CAbil", ab);
                if (!e || e->tag != "CAbilTransport") continue;
                req = ctx.cat->button_requirement(ab, "Load");
                break;
            }
            it = load_requirements_.emplace(u.catalog_id, req).first;
        }
        if (!it->second.empty() && !data::eval_requirement(*ctx.cat, it->second, "Use", pass.rules.tech_state_of(ctx, u.player)))
            rows.cargo_ok[u.id] = 0;
    }
}

void HudView::advance_trails(const MatchContext& ctx) {
    const std::size_t n = ctx.world.units().size();
    trail_life.resize(n, -1.0f);
    trail_shield.resize(n, -1.0f);
    rate_life.resize(n, 0.0f);
    rate_shield.resize(n, 0.0f);
    const int now = int(ctx.world.tick());
    const float dt = trail_tick < 0 ? 0.0f : float(now - trail_tick) / float(sim::World::kTicksPerSecond);
    trail_tick = now;
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.hp_max.raw() <= 0) continue;
        advance_trail(float(u.hp.to_double() / u.hp_max.to_double()), dt, trail_life[u.id], rate_life[u.id]);
        if (u.shields_max.raw() > 0)
            advance_trail(float(u.shields.to_double() / u.shields_max.to_double()), dt, trail_shield[u.id], rate_shield[u.id]);
    }
}

void HudView::render_status(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& shown,
                            std::unordered_map<std::string, float>& display_heights) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    StatusRows rows = status_rows(ctx, pass, display_heights);
    pass.lap.lap("ov.status_prep");
    check_cargo(ctx, pass, rows);
    advance_trails(ctx);
    render::UnitOverlay::StatusBarOptions opts;
    opts.mode = bar_mode;
    opts.team_colored = player_options().team_life;
    opts.reveal_all = pass.alt_held;
    opts.own_rows = !OMC_ENV_ONCE("OMC_NO_OWN_STATUS_ROWS");
    opts.viewer_player = pass.viewed;
    opts.selection = &shown;
    opts.anchor_z = &rows.anchor_z;
    opts.bar_width = &rows.bar_w;
    opts.bar_offset = &rows.bar_off;
    opts.rows_off = &rows.rows_off;
    opts.forced = &pass.presentation.forced_bars;
    opts.durations = &pass.presentation.duration_bars;
    opts.cargo_ok = &rows.cargo_ok;
    opts.px_scale = float(view_h) / 900.0f;
    opts.life_trail = &trail_life;
    opts.shield_trail = &trail_shield;
    pass.lap.lap("ov.status_opts");
    static const bool kStatusLayerOld = std::getenv("OMC_STATUS_LAYER_OLD") != nullptr;
    pass.tiled = !pass.pen.blit_old && !kStatusLayerOld && !keep_status_layer;
    const render::Mat4 view = pass.camera.control.view_proj(float(view_w) / float(view_h));
    if (pass.tiled) unit_overlay_.render_status_layer(status_tiles_, ctx.world, view, view_w, view_h, opts);
    else unit_overlay_.render_status_into(status_px_, status_y0_, status_y1_, ctx.world, view, view_w, view_h, opts);
    if (keep_status_layer) status_layer = status_px_;
    pass.lap.lap("ov.status");
}

void HudView::status_over(std::uint8_t* row, int y, int view_w) const {
    for (int c = 0; c < status_tiles_.cols(); ++c)
        if (const std::uint8_t* t = status_tiles_.row(c, y)) {
            const int x = c * render::StatusLayer::kTileW;
            hud_blit::over(row + std::size_t(x) * 4, t, std::size_t(std::min(render::StatusLayer::kTileW, view_w - x)));
        }
}

}

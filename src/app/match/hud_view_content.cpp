#include "match_internal.hpp"

namespace omc::app {

void HudView::lead_race(const MatchContext& ctx, HudPass& pass) const {
    if (ctx.cat && pass.content.lead_unit < ctx.world.units().size()) {
        switch (ctx.cat->unit_race_index(ctx.world.units()[pass.content.lead_unit].catalog_id)) {
            case 1: pass.content.lead_wireframe.race = WireRace::Protoss; break;
            case 2: pass.content.lead_wireframe.race = WireRace::Zerg; break;
            case 0: pass.content.lead_wireframe.race = WireRace::Terran; break;
            default: break;
        }
    }
}

void HudView::neutral_summary(const MatchContext& ctx, HudPass& pass) const {
    if (pass.single >= ctx.world.units().size()) return;
    const sim::Unit& s = ctx.world.unit(pass.single);
    if (s.player >= 0 || pass.info_off) return;
    const bool gas = pass.single < pass.layout.unit_type.size() &&
                     pass.layout.unit_type[pass.single] == "VespeneGeyser";
    static const bool kResOld = std::getenv("OMC_RESULT_TEXT_OLD") != nullptr;
    std::string label = gas ? "Vespene" : "Minerals";
    if (!kResOld && ctx.cat)
        if (const std::string* v = ctx.cat->strings().find(gas ? "UI/Gas" : "UI/Minerals"); v && !v->empty()) label = *v;
    pass.content.selection_summary = label + ": " + std::to_string(s.resource_left);
}

void HudView::message_styles(const MatchContext& ctx, HudPass& pass) {
    const ui::StyleSet* ss = style_set(ctx);
    if (!ss) return;
    auto fill_style = [&ss](const char* style_name, HudMessageStyle& look) {
        const ui::FontStyle st = ss->resolve(style_name);
        if (!st.ok()) return;
        look.set = true;
        look.height_pt = st.height;
        look.centred = st.hjustify == "Center";
        if (st.has_color) { look.r = st.r; look.g = st.g; look.b = st.b; }
        look.shadow = st.shadow;
        look.shadow_offset = st.shadow_offset;
    };
    fill_style("ErrorDisplay", pass.content.error_style);
    fill_style("WarningDisplay", pass.content.warning_style);
    fill_style("SubtitlePanel", pass.content.transmission_style);
}

void HudView::message_lines(HudPass& pass) {
    const bool errors_off = pass.presentation.hides(UiFrame::Errors);
    for (const HudMessage& mm : pass.messages.all()) {
        if ((pass.alert_panel || pass.alerts_off) && mm.zone == MsgZone::Alert) continue;
        if (errors_off && mm.zone == MsgZone::Error) continue;
        std::string t = mm.text;
        if (mm.count > 1) t += " x" + std::to_string(mm.count);
        pass.content.messages.push_back({mm.zone, t, mm.ttl, mm.ttl0});
    }
}

void HudView::message_pings(const MatchContext& ctx, HudPass& pass) const {
    for (const HudMessage& mm : pass.messages.all()) {
        if (mm.zone != MsgZone::Alert || !mm.has_target) continue;
        HudContent::MinimapPing ping;
        ping.x = mm.tx;
        ping.y = mm.ty;
        ping.age = std::max(0.0f, mm.ttl0 - mm.ttl);
        if (ctx.cat) {
            if (const auto pt = ctx.cat->scalar("CAlert", "Attack", "PingTime"); pt && !pt->empty())
                ping.ping_time = float(std::atof(pt->c_str()));
            if (const auto pc = ctx.cat->scalar("CAlert", "Attack", "PingColor"); pc && !pc->empty()) {
                int a = 255, r = 255, g = 0, b = 0;
                if (std::sscanf(pc->c_str(), "%d,%d,%d,%d", &a, &r, &g, &b) == 4) {
                    ping.r = std::uint8_t(r); ping.g = std::uint8_t(g); ping.b = std::uint8_t(b);
                }
            }
        }
        if (ping.age < ping.ping_time) pass.content.pings.push_back(ping);
    }
}

void HudView::fill_content(const MatchContext& ctx, HudPass& pass) {
    pass.content.resources_hidden = pass.presentation.resources_hidden;
    pass.content.supply_hidden = pass.presentation.supply_hidden;
    pass.content.minimap_off = pass.presentation.hides(UiFrame::Minimap);
    lead_race(ctx, pass);
    if (ctx.cfg.human_player >= 0 && pass.banner())
        pass.content.selection_summary = MatchResult::banner_text(pass.outcome, ctx.cat ? &ctx.cat->strings() : nullptr);
    neutral_summary(ctx, pass);
    message_styles(ctx, pass);
    message_lines(pass);
    message_pings(ctx, pass);
}

void HudView::minimap_radar(const MatchContext& ctx, HudPass& pass) {
    if (ctx.cfg.human_player < 0 || !ctx.cat) return;
    sim::SensorTowerSystem towers;
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.player != ctx.cfg.human_player || u.catalog_id.empty()) continue;
        const HudUnitFacts& facts = catalog.unit(*ctx.cat, u.catalog_id);
        const double r = facts.radar_range;
        if (r <= 0.0) continue;
        if (u.constructing && facts.radar_off_while_constructing) continue;
        towers.add(u.player, u.x, u.y, sim::Fixed::from_double(r));
        for (double ring : facts.range_rings)
            pass.content.minimap_ranges.push_back({float(u.x.to_double()), float(u.y.to_double()), float(ring)});
    }
    if (towers.count() > 0)
        for (const sim::Blip& b : towers.blips(ctx.world, ctx.cfg.human_player))
            pass.content.radar_blips.emplace_back(float(b.x.to_double()), float(b.y.to_double()));
    const data::Catalog::MinimapColors& mc = catalog.minimap_colors(*ctx.cat);
    for (int k = 0; k < 3; ++k) pass.content.blip_rgb[k] = mc.blip[std::size_t(k)];
    pass.content.blip_alpha = mc.radar_alpha;
    for (int k = 0; k < 3; ++k) pass.content.range_rgb[k] = mc.frustum[std::size_t(k)];
    pass.content.range_alpha = mc.radar_alpha;
}

void HudView::minimap_priority(const MatchContext& ctx, HudPass& pass) {
    const std::vector<std::string>& order = catalog.minimap_priority_order(*ctx.cat);
    if (order.empty()) return;
    std::size_t normal_rank = 0;
    for (std::size_t k = 0; k < order.size(); ++k)
        if (order[k] == "Normal") { normal_rank = k; break; }
    std::unordered_map<std::string, std::uint8_t> rank_of;
    pass.content.minimap_priority.assign(ctx.world.units().size(), std::uint8_t(normal_rank));
    for (const sim::Unit& u : ctx.world.units()) {
        if (u.id >= pass.content.minimap_priority.size() || u.catalog_id.empty()) continue;
        auto it = rank_of.find(u.catalog_id);
        if (it == rank_of.end()) {
            std::uint8_t rank = std::uint8_t(normal_rank);
            const std::string& cls = catalog.unit(*ctx.cat, u.catalog_id).render_priority;
            if (!cls.empty())
                for (std::size_t k = 0; k < order.size(); ++k)
                    if (order[k] == cls) { rank = std::uint8_t(k); break; }
            it = rank_of.emplace(u.catalog_id, rank).first;
        }
        pass.content.minimap_priority[u.id] = it->second;
    }
}

void HudView::minimap_colours(const MatchContext& ctx, HudPass& pass) const {
    int max_player = -1;
    for (const sim::Unit& u : ctx.world.units())
        if (u.player > max_player) max_player = u.player;
    if (max_player >= 0) {
        pass.content.player_colors.assign(std::size_t(max_player) + 1, HudContent::MinimapTeamColor{});
        for (int p = 0; p <= max_player; ++p) {
            const std::array<float, 4> base = team_colour_for(ctx.cat, p, false);
            const std::array<float, 4> sel = team_colour_for(ctx.cat, p, true);
            if (base[3] < 0.0f) continue;
            HudContent::MinimapTeamColor& tc = pass.content.player_colors[std::size_t(p)];
            for (int k = 0; k < 3; ++k) {
                tc.rgb[k] = std::uint8_t(base[std::size_t(k)] * 255.0f + 0.5f);
                tc.sel_rgb[k] = std::uint8_t(sel[std::size_t(k)] * 255.0f + 0.5f);
            }
            tc.set = true;
        }
        if (g_alliance_tint.on && ctx.cfg.human_player >= 0 && std::size_t(ctx.cfg.human_player) < pass.content.player_colors.size()) {
            const data::Catalog::OverrideColor own =
                player_options().color_blind ? blind_colour(SideColour::Self) : ctx.cat->override_color("SelfMinimap");
            HudContent::MinimapTeamColor& tc = pass.content.player_colors[std::size_t(ctx.cfg.human_player)];
            for (int k = 0; k < 3 && own.set; ++k) {
                tc.rgb[k] = std::uint8_t(own.diffuse[std::size_t(k)] * 255.0f + 0.5f);
                tc.sel_rgb[k] = std::uint8_t(own.selected[std::size_t(k)] * 255.0f + 0.5f);
            }
            tc.set = own.set || tc.set;
        } else if (ctx.cfg.human_player >= 0 && std::size_t(ctx.cfg.human_player) < pass.content.player_colors.size() &&
            !OMC_ENV_ONCE("OMC_MINIMAP_TEAM_COLOURS")) {
            HudContent::MinimapTeamColor& own = pass.content.player_colors[std::size_t(ctx.cfg.human_player)];
            own.rgb[0] = 0; own.rgb[1] = 140; own.rgb[2] = 0;
            own.sel_rgb[0] = 0; own.sel_rgb[1] = 255; own.sel_rgb[2] = 0;
            own.set = true;
        }
    }
    pass.content.minimap_selected = ctx.selection;
}

void HudView::minimap_flashes(const MatchContext& ctx, HudPass& pass) {
    const std::size_t n = ctx.world.units().size();
    if (flash_hp.size() < n) {
        flash_hp.resize(n, -1.0);
        flash_ms.resize(n, -1e9);
    }
    for (const sim::Unit& u : ctx.world.units()) {
        if (u.id >= flash_hp.size()) continue;
        const double now = u.alive ? u.hp.to_double() + u.shields.to_double() : -1.0;
        const double was = flash_hp[u.id];
        if (was >= 0.0 && now >= 0.0 && now < was) flash_ms[u.id] = ctx.clock_ms;
        flash_hp[u.id] = now;
    }
    const double hold_ms = ctx.cat ? ctx.cat->unit_damage_flash_ms() : 3000.0;
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.loaded || u.in_gas_structure || u.id >= flash_ms.size()) continue;
        if (u.minimap_radius.raw() <= 0) continue;
        if (ctx.clock_ms - flash_ms[u.id] > hold_ms) continue;
        HudContent::MinimapFlash fl;
        fl.unit = u.id;
        if (ctx.cat) {
            const std::array<std::uint8_t, 3> c = minimap_attacked_rgb(ctx.cat, u.player);
            fl.r = c[0];
            fl.g = c[1];
            fl.b = c[2];
        }
        pass.content.minimap_flashes.push_back(fl);
    }
}

void HudView::minimap_look(const MatchContext& ctx, HudPass& pass) {
    const data::Catalog::MinimapColors& mc = catalog.minimap_colors(*ctx.cat);
    for (int k = 0; k < 3; ++k) {
        pass.content.resource_rgb[k] = mc.resource[std::size_t(k)];
        pass.content.frustum_rgb[k] = mc.frustum[std::size_t(k)];
        pass.content.border_rgb[k] = mc.unit_border[std::size_t(k)];
    }
    pass.content.border_px = int(mc.border_size + 0.5f);
    pass.content.min_dot_pt = mc.min_dot_size;
    if (!ctx.store) return;
    for (const sim::Unit& u : ctx.world.units()) {
        if (!u.alive || u.loaded || u.in_gas_structure || u.catalog_id.empty()) continue;
        if (sim::World::not_drawn(u)) continue;
        if (u.minimap_radius.raw() <= 0) continue;
        const auto& look = catalog.unit(*ctx.cat, u.catalog_id).minimap_icon;
        if (!look) continue;
        const IconAtlas::Icon& ic = icons.get(*ctx.store, look->icon);
        if (!ic.ok()) continue;
        HudContent::MinimapIcon mi;
        mi.x = float(u.x.to_double());
        mi.y = float(u.y.to_double());
        mi.rgba = &ic.rgba;
        mi.tw = int(ic.w);
        mi.th = int(ic.h);
        mi.scale = look->scale;
        mi.unit = u.id;
        pass.content.minimap_icons.push_back(mi);
    }
}

void HudView::fill_minimap(const MatchContext& ctx, HudPass& pass) {
    minimap_radar(ctx, pass);
    if (ctx.cat) {
        minimap_priority(ctx, pass);
        minimap_colours(ctx, pass);
    }
    if (ctx.cfg.human_player >= 0) minimap_flashes(ctx, pass);
    if (ctx.cat) minimap_look(ctx, pass);
    pass.lap.lap("ov.content");
}

CameraFootprint HudView::camera_quad(const MatchContext& ctx, const HudPass& pass, const Control& ctrl) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    CameraFootprint cam;
    const float cxs[4] = {0.0f, float(view_w), float(view_w), 0.0f};
    const float quad_bottom = OMC_ENV_ONCE("OMC_MINIMAP_QUAD_Z0") ? float(view_h) : float(view_h) * 0.75f;
    const float cys[4] = {0.0f, 0.0f, quad_bottom, quad_bottom};
    cam.valid = true;
    for (int k = 0; k < 4 && cam.valid; ++k) {
        sim::Fixed wx, wy;
        if (ctrl.ground_point(ctx.world, ScreenPoint{cxs[k], cys[k]}, wx, wy)) {
            cam.x[k] = float(wx.to_double());
            cam.y[k] = float(wy.to_double());
            const render::Vec3 e = pass.camera.control.eye();
            const float gz = pass.camera.ground_z_at(ctx, pass.camera.control.focus.x, pass.camera.control.focus.y);
            if (k == 0 && OMC_ENV_ONCE("OMC_STATUS_ANCHOR_TRACE")) {
                
                if (quad_traced_++ < 2)
                    std::fprintf(stderr, "[minimapquad] eye %.2f %.2f %.2f focus %.2f %.2f %.2f ground %.2f target z %.2f\n", double(e.x), double(e.y), double(e.z),
                                 double(pass.camera.control.focus.x), double(pass.camera.control.focus.y), double(pass.camera.control.focus.z), double(gz), double(pass.camera.control.target().z));
            }
            if (!OMC_ENV_ONCE("OMC_MINIMAP_QUAD_Z0") && e.z > gz + 1.0f && e.z > 1.0f) {
                const float x0 = cam.x[k], y0 = cam.y[k];
                float h = OMC_ENV_ONCE("OMC_MINIMAP_QUAD_TERRAIN_HIT") ? gz : pass.camera.control.target().z;
                if (OMC_ENV_ONCE("OMC_MINIMAP_QUAD_TERRAIN"))
                    for (int it = 0; it < 4; ++it) {
                        const float tt = (e.z - h) / e.z;
                        h = pass.camera.ground_z_at(ctx, e.x + (x0 - e.x) * tt, e.y + (y0 - e.y) * tt);
                    }
                const float t = (e.z - h) / e.z;
                cam.x[k] = e.x + (x0 - e.x) * t;
                cam.y[k] = e.y + (y0 - e.y) * t;
            }
        } else {
            cam.valid = false;
        }
    }
    return cam;
}

void HudView::trace_map(const HudPass& pass) {
    if (!OMC_ENV_ONCE("OMC_ENV_TRACE") || map_traced_) return;
    map_traced_ = true;
    std::fprintf(stderr, "[minimap] map %.0f x %.0f playable (%.1f,%.1f)-(%.1f,%.1f) picture %d x %d authored %d\n", double(pass.camera.map_w), double(pass.camera.map_h),
                 double(pass.camera.playable_x0), double(pass.camera.playable_y0), double(pass.camera.playable_x1), double(pass.camera.playable_y1), pass.fog.terrain_w, pass.fog.terrain_h, int(pass.fog.terrain_authored));
}

void HudView::pick_group_pane(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& ordered) {
    if (!pass.info_off && ctx.cfg.human_player >= 0 && pass.console.authored && pass.console.authored->group_slots_ok) {
        std::vector<std::uint32_t> full;
        for (std::uint32_t id : ordered) {
            if (id >= ctx.world.units().size()) continue;
            const Unit& gu = ctx.world.unit(id);
            if (gu.alive && gu.player == ctx.cfg.human_player) full.push_back(id);
        }
        if (full.size() >= 2) {
            pass.group_pages = std::min(6, int((full.size() + std::size_t(kGroupSlots) - 1) / std::size_t(kGroupSlots)));
            if (group_page >= pass.group_pages) group_page = pass.group_pages - 1;
            if (group_page < 0) group_page = 0;
            const std::size_t first = std::size_t(group_page) * std::size_t(kGroupSlots);
            for (std::size_t i = first; i < full.size() && i < first + std::size_t(kGroupSlots); ++i) pass.group_pane.push_back(full[i]);
        }
    }
    if (pass.group_pane.size() < 2 && pass.group_pages < 2) pass.group_pane.clear();
    group_pane_ids = pass.group_pane;
    if (!pass.group_pane.empty() && !pass.banner()) pass.content.selection_summary.clear();
}

void HudView::lay_out(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& ordered) {
    if (const ui::StyleSet* ss = style_set(ctx)) {
        const ui::FontStyle rp = ss->resolve(kHudReadoutStyle);
        if (rp.ok()) pass.forced_px = int(double(rp.height) * pass.scale() + 0.5);
    }
    pass.console = console_view(pass.race);
    pick_group_pane(ctx, pass, ordered);
    pass.unit_pane = !pass.info_off && ctx.cfg.human_player >= 0 && pass.own_single != sim::kNoTarget && pass.console.authored &&
                     pass.console.authored->info.ok() &&
                     !pass.banner();
    if (pass.unit_pane || (pass.info_off && !pass.banner())) pass.content.selection_summary.clear();
    pass.content.widget_art = ctx.cfg.human_player >= 0 && ctx.store && pass.console.authored && !OMC_ENV_ONCE("OMC_NO_CONSOLE_WIDGET_ART");
}

void HudView::render_frame(const MatchContext& ctx, HudPass& pass, const CameraFootprint& cam, const MinimapBackdrop& backdrop) {
    draw::set_forced_font_px(pass.forced_px);
    pass.lap.lap("ov.layout");
    {
        OMC_PROF_SCOPE("ov.hud_render");
        HudRender::render_frame(frame_, pass.content, ctx.world, pass.camera.map_w, pass.camera.map_h, pass.pen.view_w, pass.pen.view_h, &cam,
                                &backdrop, console_tex.ok() ? &pass.console : nullptr);
    }
    draw::set_forced_font_px(0);
    pass.lap.lap("ov.hud");
}

}

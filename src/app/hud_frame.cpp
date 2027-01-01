#include "omc/app/hud_frame.hpp"

#include <cstring>

#include "omc/app/overlay_draw.hpp"
#include "omc/ui/ui_canvas.hpp"
#include "omc/core/env_once.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

void HudFrameKey::raw(const void* p, std::size_t n) {
    if (n == 0) return;
    const std::size_t at = bytes.size();
    bytes.resize(at + n);
    std::memcpy(bytes.data() + at, p, n);
}

void HudFrameKey::sampled(const std::vector<std::uint8_t>& v, std::size_t step) {
    put(reinterpret_cast<std::uintptr_t>(v.data()));
    put(v.size());
    std::uint64_t probe = 1469598103934665603ull;
    for (std::size_t i = 0; i < v.size(); i += step) probe = (probe ^ v[i]) * 1099511628211ull;
    put(probe);
}

namespace {
bool same_part(const HudFrameKey& a, std::size_t a0, std::size_t a1, const HudFrameKey& b, std::size_t b0,
               std::size_t b1) {
    return a1 - a0 == b1 - b0 && a1 > a0 && std::memcmp(a.bytes.data() + a0, b.bytes.data() + b0, a1 - a0) == 0;
}

void put_rect(HudFrameKey& key, const HudAuthoredRects::R& r) {
    key.put(r.x0);
    key.put(r.y0);
    key.put(r.x1);
    key.put(r.y1);
}

void put_extent(HudFrameKey& key, const MinimapExtent& e) {
    key.put(e.x0);
    key.put(e.y0);
    key.put(e.x1);
    key.put(e.y1);
}

void put_style(HudFrameKey& key, const HudMessageStyle& s) {
    key.put(s.set);
    key.put(s.r);
    key.put(s.g);
    key.put(s.b);
    key.put(s.centred);
    key.put(s.height_pt);
    key.put(s.shadow);
    key.put(s.shadow_offset);
}
}

bool HudFrameKey::same_base(const HudFrameKey& o) const {
    return same_part(*this, 0, base_end, o, 0, o.base_end);
}

bool HudFrameKey::same_minimap(const HudFrameKey& o) const {
    return same_part(*this, base_end, minimap_end, o, o.base_end, o.minimap_end);
}

bool HudFrameKey::same(const HudFrameKey& o) const {
    return same_part(*this, 0, bytes.size(), o, 0, o.bytes.size());
}

void HudFrame::mark(int x0, int y0, int x1, int y1) {
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::min(x1, w_);
    y1 = std::min(y1, h_);
    if (x1 <= x0) return;
    for (int y = y0; y < y1; ++y) dirty_[std::size_t(y)].add(x0, x1);
}

void HudFrame::restore_base() {
    for (int y = 0; y < h_; ++y) {
        HudSpan& d = dirty_[std::size_t(y)];
        if (d.empty()) continue;
        const std::size_t at = (std::size_t(y) * std::size_t(w_) + std::size_t(d.x0)) * 4;
        std::memcpy(pixels_.data() + at, base_.data() + at, std::size_t(d.x1 - d.x0) * 4);
        d = HudSpan{};
    }
}

void HudFrame::keep_base(std::uint32_t out_w, std::uint32_t out_h) {
    w_ = int(out_w);
    h_ = int(out_h);
    base_ = pixels_;
    dirty_.assign(out_h, HudSpan{});
    base_spans_.assign(out_h, HudSpan{});
    for (int y = 0; y < h_; ++y) {
        const std::uint8_t* row = base_.data() + std::size_t(y) * std::size_t(w_) * 4;
        int a = 0, b = w_;
        while (a < b && row[std::size_t(a) * 4 + 3] == 0) ++a;
        while (b > a && row[std::size_t(b - 1) * 4 + 3] == 0) --b;
        if (b > a) base_spans_[std::size_t(y)] = HudSpan{a, b};
    }
    ++base_builds_;
}

bool HudFrame::paste_minimap(const HudRect& mm) {
    const std::size_t row = std::size_t(mm.w()) * 4;
    if (!minimap_ready_ || minimap_.size() != row * std::size_t(mm.h())) return false;
    for (int y = 0; y < mm.h(); ++y)
        std::memcpy(pixels_.data() + (std::size_t(mm.y0 + y) * std::size_t(w_) + std::size_t(mm.x0)) * 4,
                    minimap_.data() + std::size_t(y) * row, row);
    return true;
}

void HudFrame::keep_minimap(const HudRect& mm) {
    const std::size_t row = std::size_t(mm.w()) * 4;
    minimap_.resize(row * std::size_t(mm.h()));
    for (int y = 0; y < mm.h(); ++y)
        std::memcpy(minimap_.data() + std::size_t(y) * row,
                    pixels_.data() + (std::size_t(mm.y0 + y) * std::size_t(w_) + std::size_t(mm.x0)) * 4, row);
    minimap_ready_ = true;
    ++minimap_builds_;
}

void HudFrame::join_spans() {
    spans_ = base_spans_;
    for (std::size_t y = 0; y < spans_.size(); ++y) spans_[y].add(dirty_[y].x0, dirty_[y].x1);
}

void hud_frame_key(HudFrameKey& key, const HudContent& content, const sim::World& world, float map_w,
                   float map_h, std::uint32_t out_w, std::uint32_t out_h, const CameraFootprint* cam,
                   const MinimapBackdrop* backdrop, const ConsolePanel* console) {
    const auto& [minerals, gas, supply_used, supply_max, game_seconds, resources_hidden, supply_hidden, minimap_off,
                 widget_art, idle_workers, army_units, warp_gates_ready, equipment, lead_kills,
                 selection_count, selection_owned, selection_summary, lead_unit, lead_wireframe, messages,
                 pings, marks, minimap_icons, resource_rgb, frustum_rgb, border_rgb, border_px, error_style,
                 warning_style, transmission_style, min_dot_pt, minimap_flashes, player_colors,
                 minimap_selected, minimap_priority, radar_blips, minimap_ranges, range_rgb, range_alpha,
                 blip_rgb, blip_alpha, minimap_hidden, minimap_snapshots, minimap_creep, creep_w, creep_h,
                 creep_x0, creep_y0, creep_cell, creep_rgb, creep_alpha] = content;
    (void)selection_count;
    (void)selection_owned;
    (void)lead_unit;
    (void)lead_wireframe;

    key.clear();
    const HudAuthoredRects* au = console ? console->authored : nullptr;

    key.put(out_w);
    key.put(out_h);
    key.put(ref_height());
    key.put(console && console->ok());
    if (console && console->ok()) {
        key.put(console->tw);
        key.put(console->th);
        key.sampled(*console->rgba, 4099);
    }
    key.base_end = key.bytes.size();

    const HudRect mm = minimap_off ? HudRect{} : hud_minimap_rect(out_w, out_h, console);
    key.put(minimap_off);
    key.put(mm.x0);
    key.put(mm.y0);
    key.put(mm.x1);
    key.put(mm.y1);
    key.put(map_w);
    key.put(map_h);
    key.put(au != nullptr);
    key.put(backdrop != nullptr);
    if (backdrop) {
        put_extent(key, backdrop->extent);
        put_extent(key, backdrop->terrain_extent);
        key.put(backdrop->light);
        key.put(backdrop->tw);
        key.put(backdrop->th);
        key.put(backdrop->terrain != nullptr);
        if (backdrop->terrain) key.sampled(*backdrop->terrain, 997);
        key.put(backdrop->fw);
        key.put(backdrop->fh);
        key.put(backdrop->fog != nullptr);
        if (backdrop->fog) {
            key.put(backdrop->fog->size());
            key.raw(backdrop->fog->data(), backdrop->fog->size());
        }
    }
    key.put(minimap_creep != nullptr);
    if (minimap_creep) {
        key.put(creep_w);
        key.put(creep_h);
        key.put(creep_x0);
        key.put(creep_y0);
        key.put(creep_cell);
        key.put(creep_alpha);
        for (std::uint8_t c : creep_rgb) key.put(c);
        key.put(minimap_creep->size());
        key.raw(minimap_creep->data(), minimap_creep->size());
    }
    key.minimap_end = key.bytes.size();

    key.put(backdrop ? backdrop->viewer_player : -1);
    float err_fade_s = 0.0f, warn_fade_s = 0.0f;
    if (au) {
        key.put(au->ok);
        key.put(au->resource_icons_ok);
        for (const HudAuthoredRects::R* r :
             {&au->error_display, &au->warning_display, &au->idle_button, &au->army_button, &au->warp_button,
              &au->info, &au->resource, &au->resource_label[0], &au->resource_label[1], &au->supply_label,
              &au->equipment})
            put_rect(key, *r);
        key.put(au->error_timing.max_messages);
        key.put(au->warning_timing.max_messages);
        err_fade_s = au->error_timing.fade_ms / 1000.0f;
        warn_fade_s = au->warning_timing.fade_ms / 1000.0f;
    }
    key.put(reinterpret_cast<std::uintptr_t>(draw::active_font()));
    key.put(draw::active_font() != nullptr && draw::active_font()->valid());
    key.put(draw::forced_font_px());
    key.put(draw::text_shadow_off());
    key.put(draw::text_shadow_px());

    key.put(cam != nullptr && cam->valid);
    if (cam && cam->valid) {
        for (float v : cam->x) key.put(v);
        for (float v : cam->y) key.put(v);
    }

    key.put(minerals);
    key.put(gas);
    key.put(supply_used);
    key.put(supply_max);
    key.put(game_seconds);
    key.put(resources_hidden);
    key.put(supply_hidden);
    key.put(widget_art);
    key.put(idle_workers);
    key.put(army_units);
    key.put(warp_gates_ready);
    key.put(equipment.size());
    for (const EquipmentEntry& e : equipment) {
        key.put(e.level);
        key.put(e.icon.empty());
    }
    key.put(lead_kills);
    key.text(selection_summary);
    put_style(key, error_style);
    put_style(key, warning_style);
    put_style(key, transmission_style);
    key.put(messages.size());
    for (const HudMessageLine& m : messages) {
        key.put(int(m.zone));
        key.text(m.text);
        key.put(hud_message_fade(m, err_fade_s));
        key.put(hud_message_fade(m, warn_fade_s));
    }

    for (const HudContent::MinimapPing& p : pings) {
        if (p.ping_time <= 0.0f || p.age >= p.ping_time) continue;
        key.put(true);
        key.put(p.x);
        key.put(p.y);
        key.put(p.age);
        key.put(p.ping_time);
        key.put(p.r);
        key.put(p.g);
        key.put(p.b);
    }
    key.put(false);
    key.put(marks.size());
    for (const MissionMark& m : marks) {
        key.put(m.x);
        key.put(m.y);
        key.put(m.scale);
        key.put(m.r);
        key.put(m.g);
        key.put(m.b);
    }
    key.put(minimap_icons.size());
    for (const HudContent::MinimapIcon& i : minimap_icons) {
        key.put(i.x);
        key.put(i.y);
        key.put(i.tw);
        key.put(i.th);
        key.put(i.scale);
        key.put(i.unit);
        key.put(i.rgba != nullptr);
        if (i.rgba) key.sampled(*i.rgba, 97);
    }
    for (int k = 0; k < 3; ++k) {
        key.put(resource_rgb[k]);
        key.put(frustum_rgb[k]);
        key.put(border_rgb[k]);
        key.put(range_rgb[k]);
        key.put(blip_rgb[k]);
    }
    key.put(border_px);
    key.put(min_dot_pt);
    key.put(range_alpha);
    key.put(blip_alpha);
    key.put(minimap_flashes.size());
    for (const HudContent::MinimapFlash& f : minimap_flashes) {
        key.put(f.unit);
        key.put(f.r);
        key.put(f.g);
        key.put(f.b);
    }
    key.put(player_colors.size());
    for (const HudContent::MinimapTeamColor& c : player_colors) {
        key.raw(c.rgb, sizeof(c.rgb));
        key.raw(c.sel_rgb, sizeof(c.sel_rgb));
        key.put(c.set);
    }
    key.put(minimap_selected.size());
    key.raw(minimap_selected.data(), minimap_selected.size() * sizeof(std::uint32_t));
    key.put(radar_blips.size());
    for (const std::pair<float, float>& b : radar_blips) {
        key.put(b.first);
        key.put(b.second);
    }
    key.put(minimap_ranges.size());
    for (const HudContent::MinimapRange& r : minimap_ranges) {
        key.put(r.x);
        key.put(r.y);
        key.put(r.radius);
    }
    key.put(minimap_snapshots.size());
    for (const HudContent::MinimapSnapshot& s : minimap_snapshots) {
        key.put(s.player);
        key.put(s.x);
        key.put(s.y);
        key.put(s.radius);
    }

    struct UnitKey {
        std::int64_t x, y, radius;
        std::uint32_t id;
        std::int32_t player;
        std::uint32_t priority, resource;
    };
    static_assert(sizeof(UnitKey) == 40);
    const std::vector<sim::Unit>& units = world.units();
    const std::size_t at = key.bytes.size();
    key.bytes.resize(at + units.size() * sizeof(UnitKey));
    std::size_t n = 0;
    for (const sim::Unit& u : units) {
        if (!u.alive || u.minimap_radius.raw() <= 0 || u.in_gas_structure || u.hidden) continue;
        if (u.loaded && world.cargo_hidden()) continue;
        if (u.id < minimap_hidden.size() && minimap_hidden[u.id]) continue;
        const UnitKey k{std::int64_t(u.x.raw()),
                        std::int64_t(u.y.raw()),
                        std::int64_t(u.minimap_radius.raw()),
                        u.id,
                        std::int32_t(u.player),
                        u.id < minimap_priority.size() ? minimap_priority[u.id] : 0u,
                        u.resource_left > 0 ? 1u : 0u};
        std::memcpy(key.bytes.data() + at + n * sizeof(UnitKey), &k, sizeof(UnitKey));
        ++n;
    }
    key.bytes.resize(at + n * sizeof(UnitKey));
}

}

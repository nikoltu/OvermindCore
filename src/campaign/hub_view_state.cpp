#include "omc/campaign/hub_view_state.hpp"

namespace omc::campaign {

bool HubViewState::empty() const {
    return tag_looks.empty() && !fog.has_color && !fog.has_density && !fog.has_falloff && !fog.has_start_height && day.time.empty() &&
           !day.paused && day.length_seconds == 0.0 && shakes.empty() && looks.empty() && videos.empty() && texture_groups.empty() &&
           !custom_dialog.dialog && !crawl.dialog && trigger_waits.empty() && !save_requests && screens.empty();
}

void HubViewState::save(script::StateWriter& w) const {
    w.count(tag_looks.size());
    for (const auto& [id, l] : tag_looks) {
        w.i32(id);
        w.i32(l.background_offset.x);
        w.i32(l.background_offset.y);
        w.i32(l.max_size.x);
        w.i32(l.max_size.y);
        w.i32(l.align_h);
        w.i32(l.align_v);
        w.i32(l.text_h);
        w.i32(l.text_v);
        w.i32(l.shadow);
        w.text(l.edge_image);
        w.i32(l.edge);
        w.i32(l.edge_offset.x);
        w.i32(l.edge_offset.y);
    }
    w.u8(fog.color.r);
    w.u8(fog.color.g);
    w.u8(fog.color.b);
    w.flag(fog.has_color);
    w.flag(fog.has_density);
    w.flag(fog.has_falloff);
    w.flag(fog.has_start_height);
    w.bits(fog.density);
    w.bits(fog.falloff);
    w.bits(fog.start_height);
    w.text(day.time);
    w.flag(day.paused);
    w.bits(day.length_seconds);
    w.count(shakes.size());
    for (const auto& [p, s] : shakes) {
        w.i32(p);
        w.i32(s.position);
        w.i32(s.direction);
        w.bits(s.amplitude);
        w.bits(s.frequency);
        w.bits(s.random_percent);
        w.bits(s.duration);
        w.i64(s.start_tick);
    }
    w.count(looks.size());
    for (const auto& [p, l] : looks) {
        w.i32(p);
        w.bits(l.x);
        w.bits(l.y);
        w.bits(l.duration);
        w.bits(l.velocity);
        w.bits(l.decelerate);
        w.i64(l.start_tick);
        w.flag(l.set);
    }
    w.count(videos.size());
    for (const auto& [slot, v] : videos) {
        w.text(slot);
        w.i32(v.component);
        w.i32(v.fps);
        w.i32(v.flags);
        w.i32(v.sound);
        w.text(v.attach);
        w.flag(v.playing);
        w.i64(v.start_tick);
    }
    w.count(texture_groups.size());
    for (const std::string& g : texture_groups) w.text(g);
    w.i32(custom_dialog.dialog);
    w.i32(custom_dialog.yes);
    w.i32(custom_dialog.no);
    w.flag(custom_dialog.paused);
    w.i32(crawl.dialog);
    w.i64(crawl.end_tick);
    w.count(trigger_waits.size());
    for (const TriggerWait& t : trigger_waits) {
        w.u32(t.thread);
        w.i64(t.trigger);
        w.i64(t.count);
        w.flag(t.until_done);
    }
    w.i64(save_requests);
    w.i64(save_tick);
    if (!screens.empty()) screens.save(w);
}

bool HubViewState::restore(script::StateReader& r) {
    HubViewState s;
    std::size_t n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int32_t id = r.i32();
        TextTagLook& l = s.tag_looks[id];
        l.background_offset.x = r.i32();
        l.background_offset.y = r.i32();
        l.max_size.x = r.i32();
        l.max_size.y = r.i32();
        l.align_h = r.i32();
        l.align_v = r.i32();
        l.text_h = r.i32();
        l.text_v = r.i32();
        l.shadow = r.i32();
        l.edge_image = r.text();
        l.edge = r.i32();
        l.edge_offset.x = r.i32();
        l.edge_offset.y = r.i32();
    }
    s.fog.color.r = r.u8();
    s.fog.color.g = r.u8();
    s.fog.color.b = r.u8();
    s.fog.has_color = s.fog.color.set = r.flag();
    s.fog.has_density = r.flag();
    s.fog.has_falloff = r.flag();
    s.fog.has_start_height = r.flag();
    s.fog.density = r.bits();
    s.fog.falloff = r.bits();
    s.fog.start_height = r.bits();
    s.day.time = r.text();
    s.day.paused = r.flag();
    s.day.length_seconds = r.bits();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int p = r.i32();
        CameraShake& c = s.shakes[p];
        c.position = r.i32();
        c.direction = r.i32();
        c.amplitude = r.bits();
        c.frequency = r.bits();
        c.random_percent = r.bits();
        c.duration = r.bits();
        c.start_tick = r.i64();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int p = r.i32();
        CameraLook& l = s.looks[p];
        l.x = r.bits();
        l.y = r.bits();
        l.duration = r.bits();
        l.velocity = r.bits();
        l.decelerate = r.bits();
        l.start_tick = r.i64();
        l.set = r.flag();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::string slot = r.text();
        TextureVideo& v = s.videos[slot];
        v.component = r.i32();
        v.fps = r.i32();
        v.flags = r.i32();
        v.sound = r.i32();
        v.attach = r.text();
        v.playing = r.flag();
        v.start_tick = r.i64();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.texture_groups.push_back(r.text());
    s.custom_dialog.dialog = r.i32();
    s.custom_dialog.yes = r.i32();
    s.custom_dialog.no = r.i32();
    s.custom_dialog.paused = r.flag();
    s.crawl.dialog = r.i32();
    s.crawl.end_tick = r.i64();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        TriggerWait& t = s.trigger_waits.emplace_back();
        t.thread = r.u32();
        t.trigger = r.i64();
        t.count = r.i64();
        t.until_done = r.flag();
    }
    s.save_requests = r.i64();
    s.save_tick = r.i64();
    if (!r.ok() || (!r.at_end() && !s.screens.restore(r))) return false;
    *this = std::move(s);
    return true;
}

}

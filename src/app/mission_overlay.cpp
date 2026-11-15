#include "omc/app/mission_overlay.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>

#include "omc/app/map_world.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/spawn.hpp"
#include "omc/campaign/mission_load.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/ui/font.hpp"

namespace omc::app {

namespace {

std::string lower_path(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}

bool is_mission_map_path(const std::string& path) {
    const std::string p = lower_path(path);
    return p.find(".sc2campaign/") != std::string::npos && p.size() > 7 && p.compare(p.size() - 7, 7, ".sc2map") == 0;
}

std::string strip_text_markup(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<') {
            const std::size_t e = s.find('>', i);
            if (e == std::string::npos) break;
            const std::string tag = s.substr(i, e - i + 1);
            if (tag == "<n/>" || tag == "<n />") out += ' ';
            i = e;
            continue;
        }
        out += s[i] == '\n' || s[i] == '\r' ? ' ' : s[i];
    }
    return out;
}

std::unique_ptr<MissionOverlay> MissionOverlay::open(const casc::Storage& store, const data::Catalog& cat,
                                                     const std::string& map_path) {
    if (!is_mission_map_path(map_path)) return nullptr;
    const std::string prefix = lower_path(map_path);
    try {
        std::unique_ptr<MissionOverlay> mo(new MissionOverlay());
        mo->map_ = campaign::load_mission_map(store, prefix);
        mo->world_ = build_world(mo->map_, [&cat](const std::string& type, sim::Unit& u) {
            const sim::Fixed x = u.x, y = u.y;
            const int player = u.player;
            try {
                sim::Unit m = make_unit(cat, type, player, x, y);
                m.alive = true;
                u = m;
            } catch (const std::exception&) {
            }
        });
        mo->load_ = campaign::load_mission_script(store, prefix);
        if (!mo->load_.ok()) return nullptr;
        mo->ms_ = std::make_unique<campaign::MissionScript>(mo->load_.compiled.program, mo->world_, mo->map_.objects,
                                                            mo->load_.regions, mo->load_.trigger_strings, 1);
        mo->ms_->attach(mo->load_);
        mo->ms_->set_catalog(&cat);
        const formats::LoadedMap* map = &mo->map_;
        mo->ms_->set_height_lookup([map](double x, double y) {
            return double(formats::vertex_ground_bilinear(*map, {}, 0.0f, float(x), float(y)));
        });
        if (!mo->ms_->start()) return nullptr;
        return mo;
    } catch (const std::exception&) {
        return nullptr;
    }
}

void MissionOverlay::advance_to(std::int64_t tick) {
    while (tick_ < tick) {
        ++tick_;
        world_.step();
        ms_->step_to(tick_);
    }
}

MissionText MissionOverlay::text() const {
    MissionText t;
    for (const std::string& l : ms_->overlay_lines()) t.objectives.push_back(strip_text_markup(l));
    campaign::MissionScript::Caption c;
    if (ms_->caption(c)) {
        t.speaker = strip_text_markup(c.speaker);
        t.caption = strip_text_markup(c.text);
    }
    return t;
}

void MeleeGame::mission_text_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!mission_text_) return;
    const MissionText t = mission_text_(world_.tick());
    const int sc = view_h >= 900 ? 2 : 1;
    const int lh = ui::kFontH * sc + 4 * sc;
    const int pad = 6 * sc;
    if (!t.objectives.empty()) {
        int tw = draw::text_w("Objectives", sc);
        for (const std::string& l : t.objectives) tw = std::max(tw, draw::text_w(l, sc));
        const int x0 = 8 * sc, y0 = int(view_h) / 8;
        const int x1 = x0 + tw + pad * 2, y1 = y0 + pad * 2 + lh * int(t.objectives.size() + 1);
        draw::fill_a(out, view_w, view_h, x0, y0, x1, y1, 8, 12, 20, 170);
        draw::text(out, view_w, view_h, x0 + pad, y0 + pad, "Objectives", sc, 240, 210, 120);
        for (std::size_t i = 0; i < t.objectives.size(); ++i) {
            const std::string& l = t.objectives[i];
            const bool done = l.rfind("[x]", 0) == 0, failed = l.rfind("[-]", 0) == 0;
            draw::text(out, view_w, view_h, x0 + pad, y0 + pad + lh * int(i + 1), l, sc, done ? 120 : failed ? 220 : 225,
                       done ? 220 : failed ? 110 : 232, done ? 120 : failed ? 100 : 240);
        }
    }
    if (t.caption.empty()) return;
    const int max_w = int(view_w) * 3 / 5;
    std::vector<std::string> lines;
    std::string cur;
    std::size_t i = 0;
    while (i < t.caption.size()) {
        std::size_t j = t.caption.find(' ', i);
        if (j == std::string::npos) j = t.caption.size();
        const std::string word = t.caption.substr(i, j - i);
        const std::string next = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && draw::text_w(next, sc) > max_w) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = next;
        }
        i = j + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    const bool has_speaker = !t.speaker.empty();
    int tw = has_speaker ? draw::text_w(t.speaker, sc) : 0;
    for (const std::string& l : lines) tw = std::max(tw, draw::text_w(l, sc));
    const int rows = int(lines.size()) + (has_speaker ? 1 : 0);
    const int x0 = (int(view_w) - tw) / 2 - pad, x1 = x0 + tw + pad * 2;
    const int y1 = int(view_h) * 7 / 10, y0 = y1 - pad * 2 - lh * rows;
    draw::fill_a(out, view_w, view_h, x0, y0, x1, y1, 8, 12, 20, 170);
    int y = y0 + pad;
    if (has_speaker) {
        draw::text(out, view_w, view_h, x0 + pad, y, t.speaker, sc, 240, 210, 120);
        y += lh;
    }
    for (const std::string& l : lines) {
        draw::text(out, view_w, view_h, (int(view_w) - draw::text_w(l, sc)) / 2, y, l, sc, 235, 240, 250);
        y += lh;
    }
}

}


#include <algorithm>

#include "omc/render/menu_layers.hpp"
#include "omc/app/player_options.hpp"

#include "page_kit.hpp"

namespace omc::app {

using namespace front_page;

void ShellHost::load_fonts(casc::Storage& store) {
    if (overlay_font_tried) {
        if (overlay_font.valid()) draw::set_active_font(&overlay_font);
        return;
    }
    overlay_font_tried = true;
    static const char* kMods[] = {"mods/core.sc2mod/base.sc2data/", "mods/liberty.sc2mod/base.sc2data/",
                                  "mods/swarm.sc2mod/base.sc2data/", "mods/void.sc2mod/base.sc2data/"};
    ui::StyleSet styles;
    for (const char* mod : kMods) {
        try {
            const auto bytes = store.read_by_name(std::string(mod) + "UI/FontStyles.SC2Style");
            styles.ingest(std::string(bytes.begin(), bytes.end()));
        } catch (const std::exception&) {   }
    }
    for (const char* sn : {"GlueTitle", "GlueTitleSmall", "GlueDialogTitle", "GlueLabel", "GlueValue",
                           "GlueButton", "GlueButtonSmall", "GlueDescription"}) {
        const ui::FontStyle st = styles.resolve(sn);
        if (st.has_color) style_rgb[sn] = theme::Rgb{st.r, st.g, st.b};
    }
    auto load_face = [&](const char* style_name, render::OverlayFont& into, std::string& path_out) {
        const ui::FontStyle st = styles.resolve(style_name);
        if (st.font.empty()) return false;
        for (const char* mod : kMods) {
            const std::string path = std::string(mod) + st.font;
            try {
                const auto bytes = store.read_by_name(path);
                if (into.load(bytes)) { path_out = path; return true; }
            } catch (const std::exception&) {   }
        }
        return false;
    };
    if (!load_face("GlueButton", overlay_font, face_path[0])) {
        static const char* kCandidates[] = {
            "mods/core.sc2mod/base.sc2data/UI/Fonts/Eurostile-Reg.otf",
            "mods/core.sc2mod/base.sc2data/UI/Fonts/Eurostile-Bol.otf",
            "mods/core.sc2mod/base.sc2data/UI/Fonts/BLQ55.ttf",
            "mods/core.sc2mod/base.sc2data/UI/Fonts/BLQ85.ttf",
            "mods/core.sc2mod/base.sc2data/UI/Fonts/bl.ttf",
        };
        for (const char* path : kCandidates) {
            try {
                auto bytes = store.read_by_name(path);
                if (overlay_font.load(bytes)) break;
            } catch (const std::exception&) {   }
        }
    }
    if (!load_face("GlueTitle", overlay_font_ext, face_path[1]) && overlay_font.valid()) {
        try {
            const auto bytes = store.read_by_name(face_path[0].empty() ? "mods/core.sc2mod/base.sc2data/UI/Fonts/Eurostile-Reg.otf" : face_path[0]);
            overlay_font_ext.load(bytes);
        } catch (const std::exception&) {
        }
    }
    if (!load_face("MenuBarButton", overlay_font_bold, face_path[2])) {
        for (const char* mod : kMods) {
            const std::string path = std::string(mod) + "UI/Fonts/Eurostile-Bol.otf";
            try {
                const auto bytes = store.read_by_name(path);
                if (overlay_font_bold.load(bytes)) { face_path[2] = path; break; }
            } catch (const std::exception&) {
            }
        }
    }
    if (!overlay_font_bold.valid() && overlay_font.valid() && !face_path[0].empty()) {
        try {
            overlay_font_bold.load(store.read_by_name(face_path[0]));
        } catch (const std::exception&) {
        }
    }
    if (overlay_font.valid()) draw::set_active_font(&overlay_font);
}

shell::Faces ShellHost::faces() const {
    shell::Faces f;
    f.face[0] = &overlay_font;
    f.face[1] = &overlay_font_ext;
    f.face[2] = &overlay_font_bold;
    return f;
}

void ShellHost::dress(front_page::Board& b) const {
    b.face[0] = &overlay_font;
    b.face[1] = &overlay_font_ext;
    b.style_rgb = &style_rgb;
}

void ShellHost::count_scenes(std::uint64_t renders) {
    if (renders != ui_scene_renders_seen) {
        ui_scene_renders_seen = renders;
        ui_no_scene_frames = 0;
        ui_scenes_live = true;
    } else if (ui_no_scene_frames < (1 << 30)) {
        ++ui_no_scene_frames;
    }
}

void ShellHost::forget_frame() {
    ui_sig.clear();
    ui_full_step = -1;
}

void ShellHost::drop_pictures() {
    if (!ui_canvas.empty()) std::vector<std::uint8_t>().swap(ui_canvas);
    if (ui_prev.empty()) return;
    std::vector<std::uint8_t>().swap(ui_prev);
    std::vector<std::uint8_t>().swap(ui_check);
    forget_frame();
}

void ShellHost::copy_around(std::vector<std::uint8_t>& dst, std::uint32_t view_w, std::uint32_t view_h, int x0, int y0, int x1, int y1) const {
    for (int y = 0; y < int(view_h); ++y) {
        const std::size_t row = std::size_t(y) * view_w * 4;
        if (y < y0 || y >= y1) {
            std::copy(ui_prev.begin() + std::ptrdiff_t(row), ui_prev.begin() + std::ptrdiff_t(row + std::size_t(view_w) * 4), dst.begin() + std::ptrdiff_t(row));
            continue;
        }
        std::copy(ui_prev.begin() + std::ptrdiff_t(row), ui_prev.begin() + std::ptrdiff_t(row + std::size_t(x0) * 4), dst.begin() + std::ptrdiff_t(row));
        std::copy(ui_prev.begin() + std::ptrdiff_t(row + std::size_t(x1) * 4), ui_prev.begin() + std::ptrdiff_t(row + std::size_t(view_w) * 4),
                  dst.begin() + std::ptrdiff_t(row + std::size_t(x1) * 4));
    }
}

void ShellHost::keep_part(const std::vector<std::uint8_t>& out, std::uint32_t view_w, int x0, int y0, int x1, int y1) {
    for (int y = y0; y < y1 && x1 > x0; ++y) {
        const std::size_t a = (std::size_t(y) * view_w + std::size_t(x0)) * 4, b = (std::size_t(y) * view_w + std::size_t(x1)) * 4;
        std::copy(out.begin() + std::ptrdiff_t(a), out.begin() + std::ptrdiff_t(b), ui_prev.begin() + std::ptrdiff_t(a));
    }
}

std::uint64_t ShellHost::check_misses(const std::vector<std::uint8_t>& out) const {
    if (ui_check.size() != out.size()) return out.size() / 4;
    std::uint64_t n = 0;
    for (std::size_t i = 0; i < out.size(); i += 4)
        if (out[i] != ui_check[i] || out[i + 1] != ui_check[i + 1] || out[i + 2] != ui_check[i + 2] || out[i + 3] != ui_check[i + 3]) ++n;
    return n;
}

bool ShellHost::wants_cursor(std::uint32_t view_w, std::uint32_t view_h) const {
    return software_cursor && view_w && view_h && cursor_x >= 0.0f && cursor_y >= 0.0f && !omc::platform::touch_hides_cursor();
}

void ShellHost::paint_cursor(casc::Storage& store, const std::optional<data::CursorLook>& look, render::MenuLayers& layers, std::uint32_t view_w, std::uint32_t view_h,
                             std::vector<std::uint8_t>& out) {
    if (!look) return;
    const IconAtlas::Icon& ic = cursor_icons.get(store, look->texture);
    if (!ic.ok()) return;
    const float size = cursor_scale(player_options().cursor);
    const float left = std::floor(cursor_x) - float(look->hotspot_x) * size, top = std::floor(cursor_y) - float(look->hotspot_y) * size;
    if (layers.supported && !render::menu_gpu_layers_old()) {
        layers.cursor = render::MenuCursor{true, ic.rgba.data(), std::uint32_t(ic.w), std::uint32_t(ic.h), left, top, size};
        cursor_drawn = true;
        return;
    }
    if (out.size() != std::size_t(view_w) * view_h * 4) out.assign(std::size_t(view_w) * view_h * 4, 0);
    const int ox = int(std::lround(left)), oy = int(std::lround(top)), wide = int(std::lround(float(ic.w) * size)), high = int(std::lround(float(ic.h) * size));
    for (int y = 0; y < high; ++y)
        for (int x = 0; x < wide; ++x) {
            const int px = ox + x, py = oy + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const std::size_t si = (std::size_t(y) * ic.h / std::size_t(high) * ic.w + std::size_t(x) * ic.w / std::size_t(wide)) * 4;
            const float sa = float(ic.rgba[si + 3]) / 255.0f;
            if (sa <= 0.0f) continue;
            const std::size_t di = (std::size_t(py) * view_w + std::size_t(px)) * 4;
            const float da = float(out[di + 3]) / 255.0f;
            const float oa = sa + da * (1.0f - sa);
            for (int c = 0; c < 3; ++c) {
                const float v = (float(ic.rgba[si + c]) * sa + float(out[di + c]) * da * (1.0f - sa)) / oa;
                out[di + c] = std::uint8_t(v + 0.5f);
            }
            out[di + 3] = std::uint8_t(oa * 255.0f + 0.5f);
        }
    cursor_drawn = true;
}

void ShellHost::keep_score(const MeleeGame& game, int own, int rival) {
    const sim::ScoreKeeper& sk = game.score();
    struct Def { const char* id; const char* publish; std::int32_t sim::PlayerScore::*field; };
    static const Def kRows[] = {
        {"MineralsCurrent", "MineralsCurrent", &sim::PlayerScore::minerals},
        {"VespeneCurrent", "VespeneCurrent", &sim::PlayerScore::gas},
        {"UnitsProduced", "Units Produced", &sim::PlayerScore::units_produced},
        {"UnitsLostCount", "Lost Unit Count", &sim::PlayerScore::units_lost},
        {"StructuresBuiltCount", "Structures Built", &sim::PlayerScore::structures_built},
        {"StructuresLostCount", "Structures Lost Count", &sim::PlayerScore::structures_lost},
    };
    last_score.clear();
    for (const Def& d : kRows) {
        ScoreRow r;
        r.id = d.id;
        r.publish_name = d.publish;
        for (int p = 0; p < 2; ++p) {
            const int seat = p ? rival : own;
            r.value[p] = seat >= 0 && std::size_t(seat) < sk.players() ? sk.player(seat).*d.field : 0;
        }
        last_score.push_back(std::move(r));
    }
    last_statistics = game.statistics();
    last_statistics_names.clear();
    for (std::size_t p = 0; p < last_statistics.players.size(); ++p) last_statistics_names.push_back(game.chat_sender_name(int(p)));
}

void ShellHost::keep_players(const MeleeGame& game, const std::vector<MeleeSlot>& slots, int ai_difficulty) {
    const sim::World& w = game.world();
    const std::int32_t wk = w.winning_team();
    last_players.clear();
    for (std::size_t p = 0; p < slots.size(); ++p) {
        MatchPlayerCard c;
        c.race = slots[p].race;
        c.team = slots[p].team;
        c.controller = slots[p].controller;
        c.difficulty = slots[p].controller == MeleeSlot::Controller::AI ? (slots[p].difficulty > 0 ? slots[p].difficulty : ai_difficulty) : 0;
        c.won = wk != -1 && w.alliance_key(std::int32_t(p)) == wk;
        last_players.push_back(c);
    }
}

void ShellHost::draw_score_table(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, LobbyRace p0, LobbyRace p1) const {
    if (last_score.empty() || out.size() < std::size_t(view_w) * view_h * 4) return;
    Board b{out, view_w, view_h};
    dress(b);
    const int row_h = b.s(36), pad = b.s(theme::kScreenPad);
    const int x0 = pad, x1 = int(view_w) - pad;
    const int y0 = b.s(theme::kFlowStripH) + b.s(theme::kPagePad) + b.s(60);
    const int rows = int(last_score.size()) + 1;
    panel(b, x0, y0, x1, y0 + rows * row_h + b.s(theme::kPagePad), theme::kSurface, theme::kAlphaPanel, theme::kBorderStrong);
    const int col_w = (x1 - x0) / 4;
    const int cx1 = x0 + 2 * col_w, cx2 = x0 + 3 * col_w;
    int y = y0 + b.s(theme::kPagePad) / 2;
    text_left(b, x0 + pad, y, y + row_h, "SCORE", theme::kTypeSectionHead, theme::kAccent, x1);
    text_box(b, cx1, y, cx1 + col_w, y + row_h, std::string("Player 1 (") + lobby_race_name(p0) + ")", theme::kTypeSubHead, theme::kTextHi);
    text_box(b, cx2, y, cx2 + col_w, y + row_h, std::string("Player 2 (") + lobby_race_name(p1) + ")", theme::kTypeSubHead, theme::kTextHi);
    for (const ScoreRow& r : last_score) {
        y += row_h;
        draw::fill_a(b.out, b.w, b.h, x0 + 1, y, x1 - 1, y + 1, theme::kBorderRow.r, theme::kBorderRow.g, theme::kBorderRow.b, 255);
        text_left(b, x0 + pad, y, y + row_h, r.publish_name, theme::kTypeBody, theme::kTextBody, cx1);
        text_box(b, cx1, y, cx1 + col_w, y + row_h, std::to_string(r.value[0]), theme::kTypeBody, theme::kTextCell);
        text_box(b, cx2, y, cx2 + col_w, y + row_h, std::to_string(r.value[1]), theme::kTypeBody, theme::kTextCell);
    }
}

}

#include "omc/app/shell_mission_panel.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <exception>

#include "omc/app/front_end.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
using theme::Rgb;

namespace {

constexpr float kRefW = 1536.0f, kRefH = 863.0f, kFrameSpan = 1356.0f;
constexpr float kTouchH = 44.0f;
constexpr Rgb kLabelInk{70, 100, 110}, kNameInk{200, 205, 200}, kObjectiveInk{160, 195, 200}, kSpeakerInk{230, 190, 40};
constexpr Rgb kBoxFill{8, 20, 28}, kBoxEdge{52, 82, 94}, kStripFill{20, 42, 52};

constexpr const char* kPlaying = "mission_panel/playing";
constexpr const char* kLine = "mission_panel/line";
constexpr const char* kSince = "mission_panel/since";
constexpr const char* kVoice = "mission_panel/voice";
constexpr const char* kTip = "mission_panel/tip";
constexpr const char* kLevel = "mission_panel/level";
constexpr const char* kLevelList = "mission_panel/levels";

int number(const UiState& st, const char* key, int fallback) {
    auto it = st.num.find(key);
    return it == st.num.end() ? fallback : it->second;
}

struct Painter {
    Ui& ui;
    const MissionPanelGeom& g;

    theme::Type type(float em, theme::Face face = theme::Face::Standard) const {
        const float s = ui.scale() > 0.0f ? ui.scale() : 1.0f;
        return theme::Type{std::max(1, int(std::lround(std::max(8.0f, em * g.k) / s))), 0.0f, face};
    }

    std::vector<std::string> wrap(const std::string& s, int width, const theme::Type& t, std::size_t most) const {
        std::vector<std::string> out;
        std::string cur, word;
        const std::string body = plain_text(s) + "\n";
        const auto take = [&] {
            if (word.empty()) return;
            const std::string next = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && out.size() + 1 < most && ui.text_width(next, t) > width) {
                out.push_back(cur);
                cur = word;
            } else {
                cur = next;
            }
            word.clear();
        };
        for (char c : body) {
            if (c != ' ' && c != '\n') {
                word += c;
                continue;
            }
            take();
            if (c == '\n' && !cur.empty() && out.size() + 1 < most) {
                out.push_back(cur);
                cur.clear();
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    }

    void centred_lines(Rect r, const std::string& s, const theme::Type& t, Rgb ink, float pitch, std::size_t most, Align a) const {
        const std::vector<std::string> lines = wrap(s, r.w(), t, most);
        const int lh = g.px(pitch);
        int y = (r.y0 + r.y1 - lh * int(lines.size())) / 2;
        for (const std::string& l : lines) {
            ui.text(Rect{r.x0, y, r.x1, y + lh}, l, t, ink, a);
            y += lh;
        }
    }

    void key_label(Rect r, const std::string& s, const theme::Type& t, Rgb ink, char key) const {
        ui.text(r, s, t, ink, Align::Centre);
        if (!key || s.empty()) return;
        const int full = ui.text_width(s, t);
        if (full > r.w()) return;
        const int x = r.x0 + (r.w() - full) / 2;
        const int em = int(std::lround(float(t.px) * ui.scale()));
        const int y = (r.y0 + r.y1) / 2 + em / 2;
        ui.fill(Rect{x, y, x + ui.text_width(s.substr(0, 1), t), y + std::max(1, g.px(1.0f))}, ink);
    }

    void box(Rect r) const {
        ui.fill(r, kBoxFill);
        ui.edge(r, kBoxEdge);
    }

    void part(const char* id, Rect r, const std::string& label = {}) const { ui.publish_region(std::string("mission_panel/") + id, r, label); }
};

char first_key(const std::string& label, std::string& taken) {
    if (label.empty() || !std::isalpha(static_cast<unsigned char>(label[0]))) return 0;
    const char c = char(std::toupper(static_cast<unsigned char>(label[0])));
    if (taken.find(c) != std::string::npos) return 0;
    taken += c;
    return c;
}

struct PlanetDisc {
    const void* pixels = nullptr;
    int side = 0;
    std::vector<std::uint8_t> rgba;
};

const std::vector<std::uint8_t>& planet_disc(const IconAtlas::Icon& img, int side) {
    static PlanetDisc c;
    if (c.pixels == img.rgba.data() && c.side == side) return c.rgba;
    c.pixels = img.rgba.data();
    c.side = side;
    c.rgba.assign(std::size_t(side) * std::size_t(side) * 4, 0);
    draw::clip_stack().push_back(draw::ClipRect{});
    draw::blit_fit(c.rgba, std::uint32_t(side), std::uint32_t(side), 0, 0, side, side, img.rgba.data(), img.w, img.h, draw::Fit::Cover);
    draw::clip_pop();
    const float rad = float(side) * 0.5f;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const float dx = float(x) + 0.5f - rad, dy = float(y) + 0.5f - rad;
            const float edge = std::clamp(rad - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            std::uint8_t& a = c.rgba[(std::size_t(y) * std::size_t(side) + std::size_t(x)) * 4 + 3];
            a = std::uint8_t(float(a) * edge);
        }
    return c.rgba;
}

void paint_planet(Ui& ui, const MissionPanelGeom& g, Rect disc, Rect screen, const IconAtlas::Icon& img, bool motion) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || disc.empty()) return;
    int x0 = std::max(disc.x0, screen.x0), y0 = std::max(disc.y0, screen.y0), x1 = std::min(disc.x1, screen.x1), y1 = std::min(disc.y1, screen.y1);
    if (motion) ui_repaint().note_anim(x0, y0, x1, y1);
    if (!draw::clip_span(ui.view_w(), ui.view_h(), x0, y0, x1, y1)) return;
    const int side = disc.w();
    const int pitch = std::max(3, g.px(4.0f));
    const int drift = motion ? int(std::fmod(ui.fx().clock_ms * 0.012f * g.k, float(pitch))) : 0;
    if (ui::PaintProbe& pb = ui::paint_probe(); pb.on) {
        ui::PaintHash k;
        k.add(14, disc.x0, disc.y0, side, x0, y0, x1, y1, pitch, drift);
        k.image(img.rgba.data(), img.w, img.h);
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    const std::vector<std::uint8_t>& src = planet_disc(img, side);
    for (int y = y0; y < y1; ++y) {
        const bool dark = (y - disc.y0 + pitch - drift) % pitch == 0;
        std::uint8_t* p = &(*out)[(std::size_t(y) * ui.view_w() + std::size_t(x0)) * 4];
        const std::uint8_t* q = &src[(std::size_t(y - disc.y0) * std::size_t(side) + std::size_t(x0 - disc.x0)) * 4];
        for (int x = x0; x < x1; ++x, p += 4, q += 4) {
            const int m = dark ? 5 : 8;
            draw::blend_raw(p, std::uint8_t(q[0] * m / 8), std::uint8_t(q[1] * m / 8), std::uint8_t(q[2] * m / 8), q[3]);
        }
    }
}

void paint_noise(Ui& ui, Rect r) {
    std::vector<std::uint8_t>* out = ui.canvas();
    int x0 = r.x0, y0 = r.y0, x1 = r.x1, y1 = r.y1;
    if (!out || !draw::clip_span(ui.view_w(), ui.view_h(), x0, y0, x1, y1)) return;
    if (ui::PaintProbe& pb = ui::paint_probe(); pb.on) {
        ui::PaintHash k;
        k.add(15, r.x0, r.y0, x0, y0, x1, y1);
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            std::uint32_t h = std::uint32_t(x - r.x0) * 374761393u + std::uint32_t(y - r.y0) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            const std::uint8_t v = std::uint8_t(10u + ((h >> 16) & 31u));
            draw::blend_raw(&(*out)[(std::size_t(y) * ui.view_w() + std::size_t(x)) * 4], v, std::uint8_t(v + 4), std::uint8_t(v + 8), 255);
        }
}

void begin_line(UiState& st, const MissionPanelData& d, const MissionVoice& voice, int line) {
    st.num[kPlaying] = 1;
    st.num[kLine] = line;
    st.num[kSince] = int(st.clock_ms);
    const std::string& sound = d.briefing[std::size_t(line)].sound;
    st.num[kVoice] = voice.play && !sound.empty() ? voice.play(sound) : -1;
}

void end_briefing(UiState& st, const MissionVoice& voice) {
    const int id = number(st, kVoice, -1);
    if (number(st, kPlaying, 0) && id >= 0 && voice.stop) voice.stop(id);
    st.num[kPlaying] = 0;
    st.num[kVoice] = -1;
}

void step_briefing(UiState& st, const MissionPanelData& d, const MissionVoice& voice) {
    if (!number(st, kPlaying, 0)) return;
    const int line = number(st, kLine, 0);
    if (line < 0 || std::size_t(line) >= d.briefing.size()) {
        end_briefing(st, voice);
        return;
    }
    const int id = number(st, kVoice, -1), length = d.briefing[std::size_t(line)].length_ms;
    bool over = false;
    if (id >= 0 && voice.active) over = !voice.active(id);
    else if (length > 0) over = int(st.clock_ms) - number(st, kSince, 0) >= length;
    if (!over) return;
    if (std::size_t(line) + 1 < d.briefing.size()) begin_line(st, d, voice, line + 1);
    else end_briefing(st, voice);
}

int level_list(Ui& ui, const Painter& p, const MissionPanelData& d, Rect field, int level) {
    const int n = int(d.levels.size());
    PulldownGeom pg;
    pg.item_h = std::max(int(kTouchH), field.h());
    const Rect list{field.x0, field.y0 - pg.height(n), field.x1, field.y0};
    if (!ui.modal_begin_bare(kLevelList, list)) return level;
    int picked = 0, hot = -1;
    for (int i = 0; i < n; ++i) {
        Ui::BareLook look;
        const std::string id = kLevel + std::to_string(i + 1);
        if (ui.bare_button(id, pg.row(list, i), d.levels[std::size_t(i)], Opts{}, &look)) picked = i + 1;
        if (ui.state().focus == id && ui.enter_pending()) {
            ui.use_enter();
            picked = i + 1;
        }
        if (look.hover > 0.5f || look.focused) hot = i;
    }
    if (ui.painting()) {
        if (!(ui.skin() && ui.skin()->pulldown_menu(ui, list, d.levels, pg, level - 1, hot))) {
            ui.fill(list, kBoxFill);
            for (int i = 0; i < n; ++i) {
                const Rect row = pg.row(list, i);
                if (i == level - 1 || i == hot) ui.fill(row, i == hot ? Rgb{40, 76, 92} : kStripFill);
                ui.text(row.inset(p.g.px(8.0f)), d.levels[std::size_t(i)], p.type(18.0f), kNameInk);
            }
            ui.edge(list, kBoxEdge);
        }
    }
    const UiState& st = ui.state();
    const bool outside = ui.input() && st.down && !st.prev_down && !list.hit(st.mouse_x, st.mouse_y);
    ui.modal_end();
    if (picked > 0 || outside) ui.close_modal();
    return picked > 0 ? picked : level;
}

}

MissionPanelGeom::MissionPanelGeom(std::uint32_t view_w, std::uint32_t view_h) {
    k = std::min(float(view_h) / kRefH, float(view_w) / kFrameSpan);
    ox = (float(view_w) - kRefW * k) * 0.5f;
    oy = (float(view_h) - kRefH * k) * 0.5f;
}

Rect MissionPanelGeom::at(float x, float y, float w, float h) const {
    return Rect{int(std::lround(ox + x * k)), int(std::lround(oy + y * k)), int(std::lround(ox + (x + w) * k)), int(std::lround(oy + (y + h) * k))};
}

int MissionPanelGeom::px(float v) const { return int(std::lround(v * k)); }

Rect MissionPanelGeom::touch(Rect r) const {
    const int want = std::max(int(kTouchH), px(kTouchH)), add = want - r.h();
    if (add <= 0) return r;
    return Rect{r.x0, r.y0 - add / 2, r.x1, r.y0 - add / 2 + want};
}

namespace {

void text_line(Ui& ui, const Painter& p, const char* id, float x, float y, float w, float em, const std::string& s, Rgb ink) {
    const Rect r = p.g.at(x, y - em * 0.2f, w, em);
    ui.text(r, s, p.type(em, theme::Face::Standard), ink);
    p.part(id, r, s);
}

void paint_frame(Ui& ui, const Painter& p, const MissionPanelData& d, const Rect& frame, const Rect& screen) {
    if (d.frame && d.frame->ok()) {
        ui.stretch(frame, d.frame);
    } else {
        ui.fill(frame, Rgb{22, 27, 31});
        ui.edge(frame, Rgb{58, 68, 74});
        ui.fill(screen, Rgb{5, 14, 20});
        ui.edge(screen, kBoxEdge);
    }
    p.part("frame", frame);
    p.part("screen", screen);
}

void mission_texts(Ui& ui, const Painter& p, const MissionPanelData& d) {
    const MissionPanelGeom& g = p.g;
    text_line(ui, p, "name_label", 263.0f, 133.0f, 500.0f, 14.0f, "MISSION", kLabelInk);
    text_line(ui, p, "name", 262.0f, 160.0f, 520.0f, 24.0f, d.name, kNameInk);
    const std::string& goal = d.objective.empty() ? d.summary : d.objective;
    if (!goal.empty()) {
        if (!d.objective.empty()) text_line(ui, p, "objective_label", 263.0f, 200.0f, 500.0f, 14.0f, "OBJECTIVE", kLabelInk);
        const bool short_room = !d.reward.empty();
        const Rect r = g.at(262.0f, 220.0f, 520.0f, short_room ? 34.0f : 270.0f);
        const theme::Type t = p.type(15.0f);
        const int lh = g.px(short_room ? 17.0f : 19.0f);
        int y = r.y0;
        for (const std::string& l : p.wrap(goal, r.w(), t, std::size_t(std::max(1, r.h() / std::max(1, lh))))) {
            ui.text(Rect{r.x0, y, r.x1, y + lh}, l, t, kObjectiveInk);
            y += lh;
        }
        p.part(d.objective.empty() ? "summary" : "objective", r, plain_text(goal));
    }
    if (!d.reward.empty()) {
        text_line(ui, p, "reward_label", 263.0f, 257.0f, 500.0f, 14.0f, "REWARD", kLabelInk);
        text_line(ui, p, "reward", 262.0f, 280.0f, 500.0f, 20.0f, d.reward, kObjectiveInk);
    }
}

void caption_strip(Ui& ui, const Painter& p, const MissionPanelData& d) {
    const MissionPanelGeom& g = p.g;
    if (!d.has_contact() && !d.has_tech()) return;
    const Rect strip = g.at(417.0f, 697.0f, 704.0f, 25.0f);
    ui.fill(strip, kStripFill, 200);
    const theme::Type t = p.type(14.0f);
    if (d.has_contact()) {
        const Rect r = g.at(449.0f, 697.0f, 300.0f, 25.0f);
        ui.text(r, "CONTACT", t, kObjectiveInk);
        p.part("contact_caption", r, "CONTACT");
    }
    if (d.has_tech()) {
        const Rect r = g.at(785.0f, 697.0f, 300.0f, 25.0f);
        ui.text(r, "TECHNOLOGY", t, kObjectiveInk, Align::Right);
        p.part("tech_caption", r, "TECHNOLOGY");
    }
}

void tech_box(Ui& ui, const Painter& p, const MissionPanelData& d, bool motion) {
    const MissionPanelGeom& g = p.g;
    const Rect box = g.at(1122.0f, 508.0f, 169.0f, 242.0f), head = g.at(1122.0f, 508.0f, 169.0f, 32.0f);
    p.box(box);
    ui.fill(head, kStripFill);
    ui.text(Rect{head.x0 + g.px(8.0f), head.y0, head.x1 - g.px(8.0f), head.y1}, d.tech_name, p.type(15.0f), kNameInk, Align::Right);
    p.part("tech", box, d.tech_name);
    const Rect pic = g.at(1135.0f, 542.0f, 150.0f, 150.0f);
    if (d.tech_picture && ui.painting()) {
        ui.picture(pic, d.tech_picture(pic.w(), pic.h(), motion ? ui.fx().clock_ms : 0.0f));
        if (motion) ui_repaint().note_anim(pic.x0, pic.y0, pic.x1, pic.y1);
    }
    if (d.tech_picture) p.part("tech_picture", pic);
    if (!d.tech_text.empty()) {
        const Rect r = g.at(1127.0f, 715.0f, 159.0f, 32.0f);
        p.centred_lines(r, d.tech_text, p.type(12.0f), kObjectiveInk, 14.0f, 2, Align::Centre);
        p.part("tech_text", r, d.tech_text);
    }
}

void paint_contact(Ui& ui, const Painter& p, const MissionPanelData& d, const Rect& face, bool playing) {
    if (playing && d.contact_portrait && d.contact_portrait->ok()) {
        ui.picture(face, d.contact_portrait, draw::Fit::Cover);
        p.part("portrait", face);
    } else {
        paint_noise(ui, face);
        p.part("noise", face);
    }
}

void briefing_label(Ui& ui, const Painter& p, const Rect& play_r, bool playing, const Ui::BareLook& look, std::string& keys) {
    const std::string label = playing ? "STOP" : "PLAY";
    const char key = first_key(label, keys);
    if (ui.painting() && !(ui.skin() && ui.skin()->button(ui, play_r, std::string(), ButtonKind::Normal, look.hover, look.pressed, true))) {
        ui.fill(play_r, look.hover > 0.5f ? Rgb{36, 66, 80} : kStripFill);
        ui.edge(play_r, kBoxEdge);
    }
    p.key_label(play_r, label, p.type(14.0f), kNameInk, key);
    ui.focus_outline(play_r, look.focused);
}

void paint_speech(Ui& ui, const Painter& p, const MissionBriefingLine& l) {
    const MissionPanelGeom& g = p.g;
    const Rect bar = g.at(273.0f, 672.0f, 930.0f, 46.0f);
    ui.fill(bar, Rgb{0, 0, 0}, 220);
    ui.edge(bar, kBoxEdge);
    const theme::Type t = p.type(16.0f);
    const int pad = g.px(12.0f), sw = l.speaker.empty() ? 0 : ui.text_width(l.speaker, t) + pad;
    if (sw) ui.text(Rect{bar.x0 + pad, bar.y0, bar.x0 + pad + sw, bar.y1}, l.speaker, t, kSpeakerInk);
    p.centred_lines(Rect{bar.x0 + pad + sw, bar.y0, bar.x1 - pad, bar.y1}, l.text, t, kNameInk, 20.0f, 2, Align::Left);
    p.part("speech", bar, l.speaker + "|" + l.text);
}

bool contact_box(Ui& ui, const Painter& p, const MissionPanelData& d, const MissionVoice& voice, const Rect& contact, std::string& keys) {
    const MissionPanelGeom& g = p.g;
    UiState& st = ui.state();
    bool tip = false;
    const auto toggle = [&] {
        if (number(st, kPlaying, 0)) end_briefing(st, voice);
        else begin_line(st, d, voice, 0);
    };
    const Rect head = g.at(247.0f, 508.0f, 169.0f, 25.0f);
    const Rect face{contact.x0, head.y1, contact.x1, contact.y1};
    if (!d.contact_tip.empty()) {
        Ui::BareLook look;
        const char* id = "mission_panel/contact";
        if (ui.bare_button(id, contact, d.contact_name, Opts{}, &look)) st.num[kTip] = number(st, kTip, 0) ? 0 : 1;
        else if (ui.input() && !st.hot.empty() && st.hot != id) st.num[kTip] = 0;
        tip = st.hot == id || look.focused || number(st, kTip, 0) != 0;
    } else {
        p.part("contact", contact, d.contact_name);
    }
    Rect play_r;
    Ui::BareLook look;
    if (!d.briefing.empty()) {
        play_r = g.at(273.0f, 757.0f, 116.0f, 28.0f);
        std::string probe;
        const std::string before = number(st, kPlaying, 0) ? "STOP" : "PLAY";
        Opts o;
        o.hotkey = first_key(before, probe);
        if (ui.bare_button("mission_panel/briefing", g.touch(play_r), before, o, &look)) toggle();
    }
    const bool playing = number(st, kPlaying, 0) != 0;
    p.box(contact);
    paint_contact(ui, p, d, face, playing);
    ui.fill(head, kStripFill);
    ui.text(Rect{head.x0 + g.px(8.0f), head.y0, head.x1 - g.px(8.0f), head.y1}, d.contact_name, p.type(15.0f), kNameInk);
    ui.edge(contact, kBoxEdge);
    if (!d.briefing.empty()) briefing_label(ui, p, play_r, playing, look, keys);
    const int at = number(st, kLine, 0);
    if (playing && at >= 0 && std::size_t(at) < d.briefing.size()) paint_speech(ui, p, d.briefing[std::size_t(at)]);
    return tip;
}

void level_caption(Ui& ui, const Painter& p) {
    const MissionPanelGeom& g = p.g;
    const Rect caption = g.at(453.0f, 738.0f, 84.0f, 29.0f);
    p.centred_lines(caption, "SELECT YOUR DIFFICULTY", p.type(11.0f), kObjectiveInk, 13.0f, 2, Align::Right);
    p.part("level_caption", caption, "SELECT YOUR DIFFICULTY");
    const Rect arrow = g.at(545.0f, 744.0f, 14.0f, 18.0f);
    for (int i = 0; i < arrow.w(); ++i) {
        const int half = arrow.h() * (arrow.w() - i) / (2 * std::max(1, arrow.w())), cy = (arrow.y0 + arrow.y1) / 2;
        ui.fill(Rect{arrow.x0 + i, cy - half, arrow.x0 + i + 1, cy + half}, kObjectiveInk);
    }
}

void level_field(Ui& ui, const Painter& p, const MissionPanelData& d, const Rect& field, int level) {
    const MissionPanelGeom& g = p.g;
    UiState& st = ui.state();
    const std::string& now = d.levels[std::size_t(level - 1)];
    Ui::BareLook look;
    if (ui.bare_button(kLevel, g.touch(field), now, Opts{}, &look)) {
        ui.open_modal(kLevelList);
        st.focus = kLevel + std::to_string(level);
    }
    if (ui.painting() && !(ui.skin() && ui.skin()->pulldown(ui, field, now, look.hover, true))) {
        ui.fill(field, look.hover > 0.5f ? Rgb{36, 66, 80} : kStripFill);
        ui.edge(field, kBoxEdge);
        ui.text(field.inset(g.px(12.0f)), now, p.type(18.0f), kNameInk);
        const int cx = field.x1 - g.px(20.0f), cy = (field.y0 + field.y1) / 2, step = std::max(1, g.px(2.0f));
        for (int i = 0; i < 4; ++i) ui.fill(Rect{cx - (4 - i) * step, cy + (i - 2) * step, cx + (4 - i) * step, cy + (i - 1) * step}, kObjectiveInk);
    }
    ui.focus_outline(field, look.focused);
}

bool start_button(Ui& ui, const Painter& p, std::string& keys) {
    const MissionPanelGeom& g = p.g;
    const UiState& st = ui.state();
    const Rect r = g.at(776.0f, 730.0f, 191.0f, 50.0f);
    const std::string label = "START MISSION";
    Opts o;
    o.trigger = "Play / Start Mission";
    o.hotkey = first_key(label, keys);
    Ui::BareLook look;
    bool start = ui.bare_button("mission_panel/start", g.touch(r), label, o, &look);
    if (ui.enter_pending() && st.modal.empty()) {
        ui.use_enter();
        start = true;
    }
    for (int i = 6; i > 0; --i) {
        const int s = g.px(float(i) * 1.5f);
        ui.fill(Rect{r.x0 - s, r.y0 - s, r.x1 + s, r.y1 + s}, Rgb{40, 220, 90}, 14);
    }
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const int lift = int(30.0f * look.hover) - (look.pressed ? 20 : 0);
        draw::vgrad_c(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, std::uint8_t(30 + lift), std::uint8_t(150 + lift), std::uint8_t(60 + lift),
                      std::uint8_t(20), std::uint8_t(80 + lift), std::uint8_t(34));
    }
    ui.edge(r, Rgb{110, 240, 140});
    p.key_label(r, label, p.type(18.0f, theme::Face::Bold), Rgb{235, 255, 238}, o.hotkey);
    ui.focus_outline(r, look.focused);
    return start;
}

bool close_button(Ui& ui, const Painter& p, std::string& keys) {
    const MissionPanelGeom& g = p.g;
    const Rect r = g.at(1135.0f, 769.0f, 150.0f, 32.0f);
    const std::string label = "CLOSE";
    Opts o;
    o.trigger = "CancelButton";
    o.hotkey = first_key(label, keys);
    Ui::BareLook look;
    const bool close = ui.bare_button("mission_panel/close", g.touch(r), label, o, &look);
    if (ui.painting() && !(ui.skin() && ui.skin()->button(ui, r, std::string(), ButtonKind::Normal, look.hover, look.pressed, true))) {
        ui.fill(r, look.hover > 0.5f ? Rgb{36, 66, 80} : kStripFill);
        ui.edge(r, kBoxEdge);
    }
    p.key_label(r, label, p.type(15.0f), kNameInk, o.hotkey);
    ui.focus_outline(r, look.focused);
    return close;
}

void paint_tip(Ui& ui, const Painter& p, const MissionPanelData& d, const Rect& contact) {
    const MissionPanelGeom& g = p.g;
    const theme::Type t = p.type(14.0f);
    const int lh = g.px(18.0f), pad = g.px(10.0f), w = g.px(334.0f);
    const std::vector<std::string> lines = p.wrap(d.contact_tip, w - 2 * pad, t, 10);
    const int x = contact.x1 - g.px(16.0f), y1 = contact.y0 + g.px(16.0f);
    const Rect r{x, y1 - lh * int(lines.size()) - 2 * pad, x + w, y1};
    ui.fill(r, Rgb{4, 10, 14}, 240);
    ui.edge(r, kBoxEdge);
    int y = r.y0 + pad;
    for (const std::string& l : lines) {
        ui.text(Rect{r.x0 + pad, y, r.x1 - pad, y + lh}, l, t, kNameInk);
        y += lh;
    }
    p.part("tip", r, d.contact_tip);
}

}

MissionPanelResult mission_panel(Ui& ui, const MissionPanelData& d, int level, const MissionVoice& voice, bool motion) {
    MissionPanelResult res;
    res.level = std::clamp(level, 1, std::max(1, int(d.levels.size())));
    const MissionPanelGeom g(ui.view_w(), ui.view_h());
    const Painter p{ui, g};
    UiState& st = ui.state();
    if (ui.input()) step_briefing(st, d, voice);

    if (ui.painting()) ui_repaint().note_backdrop(nullptr, -1.0, 0, 0);
    ui.fill(ui.view(), Rgb{0, 0, 0});
    const Rect frame = g.at(90.0f, 0.0f, 1342.0f, kRefH), screen = g.at(247.0f, 107.0f, 1044.0f, 643.0f);
    paint_frame(ui, p, d, frame, screen);

    if (!d.heading.empty()) {
        const Rect r = g.at(620.0f, 72.0f, 550.0f, 28.0f);
        ui.text(r, d.heading, p.type(22.0f, theme::Face::HeaderExtended), kNameInk, Align::Centre);
        p.part("heading", r, d.heading);
    }

    const Rect disc = g.at(795.0f, 175.0f, 580.0f, 580.0f);
    if (d.planet && d.planet->ok()) {
        const Rect square{disc.x0, disc.y0, disc.x1, disc.y0 + disc.w()};
        paint_planet(ui, g, square, screen, *d.planet, motion);
        p.part("planet", square);
    }

    mission_texts(ui, p, d);
    caption_strip(ui, p, d);
    if (d.has_tech()) tech_box(ui, p, d, motion);

    std::string keys;
    const Rect contact = g.at(247.0f, 508.0f, 169.0f, 242.0f);
    const bool tip = d.has_contact() && contact_box(ui, p, d, voice, contact, keys);
    level_caption(ui, p);

    const Rect field = g.at(573.0f, 730.0f, 191.0f, 50.0f);
    if (!d.levels.empty()) level_field(ui, p, d, field, res.level);

    res.start = start_button(ui, p, keys);
    res.close = close_button(ui, p, keys);
    if (tip) paint_tip(ui, p, d, contact);

    if (!d.levels.empty()) res.level = level_list(ui, p, d, field, res.level);
    if (ui.escape_pending()) {
        ui.use_escape();
        res.close = true;
    }
    if (res.close) res.start = false;
    if (res.close || res.start) end_briefing(st, voice);
    if (ui.input()) st.num["mission_panel/shown_level"] = res.level;
    return res;
}

std::map<campaign::MissionId, std::string> mission_planet_images(std::vector<std::string> scripts) {
    const std::string own = "lp_loadingScreenImage", hidden = "lp_hiddenScreenImage";
    for (std::string& s : scripts)
        for (std::size_t p = 0; (p = s.find(own, p)) != std::string::npos; p += hidden.size()) s.replace(p, own.size(), hidden);
    std::map<campaign::MissionId, std::string> out;
    for (const campaign::MissionInfo& m : campaign::mission_records(scripts))
        if (!m.loading_image.empty()) out[m.id] = m.loading_image;
    return out;
}

bool mission_has_reward_row(const campaign::CampaignFlow& flow, const campaign::MissionId& id) {
    for (const campaign::MissionInfo& m : flow.missions)
        if (m.mission && !m.map_path.empty()) return m.id != id;
    return false;
}

std::string mission_panel_frame_art() { return {}; }
std::string mission_objective(const campaign::MissionInfo&) { return {}; }
std::string mission_reward(const campaign::MissionInfo& m) {
    static const bool old = std::getenv("OMC_MISSION_REWARD_OLD") != nullptr;
    std::string out = std::to_string(m.reward);
    if (old || m.reward <= 0) return {};
    for (int at = int(out.size()) - 3; at > 0; at -= 3) out.insert(std::size_t(at), " ");
    return out;
}
std::string mission_contact_name(const campaign::MissionInfo&) { return {}; }
std::string mission_contact_tip(const campaign::MissionInfo&) { return {}; }
std::string mission_contact_portrait(const campaign::MissionInfo&) { return {}; }
std::vector<MissionBriefingLine> mission_briefing(const campaign::MissionInfo&) { return {}; }
std::string mission_tech_name(const campaign::MissionInfo&) { return {}; }
std::string mission_tech_text(const campaign::MissionInfo&) { return {}; }

bool mission_panel_old() {
    static const bool old = std::getenv("OMC_MISSION_PANEL_OLD") != nullptr;
    return old;
}

std::vector<std::string> mission_campaign_scripts(const casc::Storage& store, const std::string& root) {
    std::vector<std::string> out;
    const std::string data = root + "/" + install_ids::kDataPackage + "/";
    try {
        const core::XmlNode doc = core::xml_parse(store.read_by_name(data + "TriggerLibs/LibraryList.xml"));
        for (const core::XmlNode* lib : doc.elements("library")) {
            const std::string* name = lib->attr("external");
            if (!name) continue;
            try {
                const std::vector<std::uint8_t> b = store.read_by_name(data + *name + ".galaxy");
                out.emplace_back(b.begin(), b.end());
            } catch (const std::exception&) {
            }
        }
    } catch (const std::exception&) {
    }
    return out;
}

std::string mission_asset_path(const casc::Storage& store, const campaign::CampaignFlow& flow, std::string file) {
    if (file.find('.') == std::string::npos) return {};
    std::replace(file.begin(), file.end(), '\\', '/');
    const std::size_t slash = flow.root.rfind('/');
    const std::string folder = slash == std::string::npos ? std::string() : flow.root.substr(0, slash + 1);
    for (const std::string& pack : {flow.root, folder + flow.title_stem + install_ids::kCampaignExtension}) {
        const std::string path = pack + "/" + install_ids::kAssetPackage + "/" + file;
        try {
            if (const std::string* hit = store.resolve_name_ci(path)) return *hit;
        } catch (const std::exception&) {
        }
    }
    return {};
}

namespace {

std::string planet_picture(const casc::Storage& store, const campaign::CampaignFlow& flow, const campaign::MissionId& id) {
    static const casc::Storage* read_store = nullptr;
    static std::string read_root;
    static std::map<campaign::MissionId, std::string> paths;
    if (read_store != &store || read_root != flow.root) {
        read_store = &store;
        read_root = flow.root;
        paths = mission_planet_images(mission_campaign_scripts(store, flow.root));
        for (auto& kv : paths) kv.second = mission_asset_path(store, flow, kv.second);
    }
    auto it = paths.find(id);
    return it == paths.end() ? std::string() : it->second;
}

}

bool screen_mission_panel(Ui& ui, ShellCtx& ctx) {
    const campaign::MissionInfo* m = ctx.picked_mission();
    if (!m) return false;
    const campaign::CampaignFlow& flow = ctx.campaign_flows()[std::size_t(ctx.selected_campaign())];
    const std::vector<std::string>& titles = ctx.campaign_titles();
    MissionPanelData d;
    if (std::size_t(ctx.selected_campaign()) < titles.size()) d.heading = titles[std::size_t(ctx.selected_campaign())];
    d.name = m->title;
    d.objective = mission_objective(*m);
    d.summary = m->summary;
    if (mission_has_reward_row(flow, m->id)) d.reward = mission_reward(*m);
    d.frame = ctx.glue_image(mission_panel_frame_art());
    d.planet = ctx.data_image(planet_picture(ctx.fe.storage(), flow, m->id));
    d.contact_name = mission_contact_name(*m);
    d.contact_tip = mission_contact_tip(*m);
    d.contact_portrait = ctx.data_image(mission_contact_portrait(*m));
    d.briefing = mission_briefing(*m);
    d.tech_name = mission_tech_name(*m);
    d.tech_text = mission_tech_text(*m);
    d.levels = {"Casual", "Normal", "Hard", "Brutal"};
    const MissionPanelResult r = mission_panel(ui, d, ctx.campaign_difficulty(), MissionVoice{}, ctx.settings.bg_motion());
    ctx.set_campaign_difficulty(r.level);
    if (r.start && !ctx.start_mission("Play / Start Mission")) ctx.fx.toast("The mission could not be started.", true);
    if (r.close) ctx.router.follow("CancelButton");
    toasts(ui, ctx);
    return true;
}

ui::Rect loading_text_rect(const campaign::LoadingText& t, float view_w, float view_h, float scale) {
    const ui::Rect page{0.0f, 0.0f, view_w / scale, view_h / scale};
    const auto anchor = t.anchor >= 0 && t.anchor <= int(campaign::DialogAnchor::BottomRight) ? campaign::DialogAnchor(t.anchor) : campaign::DialogAnchor::TopLeft;
    const ui::Rect r = place_rect(page, anchor, anchor, float(t.x), float(t.y), float(t.w), float(t.h));
    return {r.x * scale, r.y * scale, r.w * scale, r.h * scale};
}

draw::Fit loading_fit(int scale) {
    constexpr int kStretch = 2;
    return scale == kStretch ? draw::Fit::Fill : draw::Fit::Cover;
}

void mission_loading_picture(Ui& ui, Rect r, const IconAtlas::Icon* img, int scale) {
    static const bool old = std::getenv("OMC_MISSION_LOADING_FIT_OLD") != nullptr;
    ui.fill(r, Rgb{0, 0, 0});
    ui.picture(r, img, old ? draw::Fit::Contain : loading_fit(scale));
}

}

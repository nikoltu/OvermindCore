#include "omc/app/hud_message_log.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/match_leave.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/menu_frame.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_theme.hpp"

namespace omc::app {

namespace {

constexpr float kLogRefHeight = 1200.0f;
constexpr float kPanelW = 900.0f, kPanelH = 800.0f, kPad = 28.0f, kTitleRow = 60.0f, kCloseRow = 84.0f;
constexpr float kCloseW = 260.0f, kCloseH = 52.0f, kTextEm = 20.0f, kTitleEm = 26.0f;
constexpr float kTallW = 760.0f, kTallH = 960.0f, kTallTitle = 86.0f, kRowInset = 12.0f, kRowGap = 8.0f;
constexpr float kFrameHalf = 498.0f, kFrameTop = 47.0f, kFrameBottom = 1162.0f;
constexpr float kListHalf = 427.0f, kListTop = 197.0f, kListBottom = 1108.0f;
constexpr float kCloseLeft = 225.0f, kCloseRight = 430.0f, kCloseTop = 1114.0f, kCloseBottom = 1156.0f;
constexpr float kInnerBottom = 1120.0f;
constexpr int kWheelRows = 3;

bool paint_log_window(RetailGlue* glue, std::uint32_t w, std::uint32_t h, std::vector<std::uint8_t>& out, const std::string& note, bool hot) {
    if (!glue || !glue->ready()) return false;
    const RetailGlue::Scene* base = glue->scene("MessageLogDialog/MessageLogDialogTemplate", w, h);
    if (!base) return false;
    RetailGlue::Scene s = *base;
    static const char* const kUnused[] = {"MessageLogTooltip", "FullscreenBlackoutImage", "SocialManagementPanel", "MoviePortrait", "SubtitleDisplay",
                                          "HelpItemListBox", "StopMovieButton", "NotificationCheckBox", "NotificationBackgroundImage",
                                          "NotificationCheckBoxLabel"};
    const std::string tint = glue->race_constant("StandardBorder");
    const unsigned long rgb = tint.size() == 6 ? std::strtoul(tint.c_str(), nullptr, 16) : 0xfffffful;
    for (std::size_t i = 0; i < s.frames.size(); ++i) {
        ui::SolvedFrame& f = s.frames[i];
        if (f.name == "TitleBorderImage") {
            s.props[i].has_color = true;
            s.props[i].r = std::uint8_t(rgb >> 16);
            s.props[i].g = std::uint8_t(rgb >> 8);
            s.props[i].b = std::uint8_t(rgb);
        }
        for (const char* n : kUnused)
            if (f.name == n) s.props[i].hidden = true;
        if (f.name == "MessageLogPanel" || (f.name == "BorderImage" && f.parent == "MessageLogPanel")) f.rect.h = kInnerBottom - f.rect.y;
        if (f.name == "BackgroundImage" && f.parent == "CloseButton") s.props[i].priority = 529;
        if (f.name == "NoHelpItemsLabel") {
            f.text = note;
            s.props[i].has_text = !note.empty();
        }
    }
    return glue->paint(s, out, w, h,
                       [hot](const std::string& owner) {
                           ui::FrameLook look;
                           look.hover = hot && owner == "CloseButton" ? 1.0f : 0.0f;
                           return look;
                       },
                       nullptr) > 0;
}

bool inside(const HudRect& r, float x, float y) {
    return x >= float(r.x0) && x < float(r.x1) && y >= float(r.y0) && y < float(r.y1);
}

std::string shown_text(const MatchLogLine& l) {
    if (l.who.empty()) return l.text;
    return l.channel.empty() ? l.who + ": " + l.text : l.who + ": [" + l.channel + "]: " + l.text;
}

theme::Rgb ink_of(MatchLogKind k) {
    switch (k) {
        case MatchLogKind::Alert: return theme::kTextMuted;
        case MatchLogKind::Chat: return theme::kTextHi;
        case MatchLogKind::Caption: return theme::kTextBody;
    }
    return theme::kTextBody;
}

std::size_t glyph_end(const std::string& s, std::size_t i) {
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) ++i;
    return i;
}

}

bool message_log_old() { return leave_dialog_old(); }

void MatchLog::add(MatchLogKind kind, int tick, std::string who, std::string text, std::string channel, int ink) {
    if (text.empty()) return;
    lines_.push_back({kind, tick, std::move(who), std::move(text), std::move(channel), ink});
    ++added_;
    if (lines_.size() > kMaxLines) lines_.pop_front();
}

void MatchLog::see_captions(int tick, const MissionText& now) {
    std::vector<MissionCaption> shown = now.captions;
    if (shown.empty() && !now.caption.empty()) {
        shown.emplace_back();
        shown.back().speaker = now.speaker;
        shown.back().text = now.caption;
    }
    for (const MissionCaption& c : shown) {
        const bool known = std::any_of(on_screen_.begin(), on_screen_.end(),
                                       [&](const MissionCaption& o) { return o.speaker == c.speaker && o.text == c.text; });
        if (!known && !c.text.empty()) add(MatchLogKind::Caption, tick, c.speaker, c.text);
    }
    on_screen_ = std::move(shown);
}

const char* resource_empty_text(bool gas) { return gas ? "Vespene geyser depleted" : "Mineral field depleted"; }

std::vector<std::string> wrap_text(const std::string& text, int width, const TextWidth& measure) {
    std::vector<std::string> out;
    std::string cur;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t j = std::min(text.find(' ', i), text.size());
        std::string word = text.substr(i, j - i);
        i = j + 1;
        if (word.empty()) continue;
        const std::string joined = cur.empty() ? word : cur + " " + word;
        if (measure(joined) <= width) {
            cur = joined;
            continue;
        }
        if (!cur.empty()) out.push_back(cur);
        while (measure(word) > width) {
            std::size_t cut = glyph_end(word, 0);
            while (cut < word.size() && measure(word.substr(0, glyph_end(word, cut))) <= width) cut = glyph_end(word, cut);
            if (cut >= word.size()) break;
            out.push_back(word.substr(0, cut));
            word.erase(0, cut);
        }
        cur = word;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

MatchLogLayout match_log_layout(std::uint32_t view_w, std::uint32_t view_h) {
    const float k = float(view_h) / kLogRefHeight;
    auto px = [k](float v) { return int(std::lround(v * k)); };
    MatchLogLayout l;
    const bool old = message_log_old();
    const int w = std::min(px(old ? kPanelW : kTallW), int(view_w)), h = px(old ? kPanelH : kTallH);
    l.panel.x0 = (int(view_w) - w) / 2;
    l.panel.y0 = (int(view_h) - h) / 2;
    l.panel.x1 = l.panel.x0 + w;
    l.panel.y1 = l.panel.y0 + h;
    l.list = {l.panel.x0 + px(kPad), l.panel.y0 + px(old ? kTitleRow : kTallTitle), l.panel.x1 - px(kPad), l.panel.y1 - px(kCloseRow)};
    const int cx = (l.panel.x0 + l.panel.x1) / 2, cw = px(kCloseW), ch = px(kCloseH);
    l.close.x0 = old ? cx - cw / 2 : l.list.x1 - cw;
    l.close.y0 = l.panel.y1 - (px(kCloseRow) + ch) / 2;
    l.close.x1 = l.close.x0 + cw;
    l.close.y1 = l.close.y0 + ch;
    if (!old) {
        l.panel = {cx - px(kFrameHalf), px(kFrameTop), cx + px(kFrameHalf), px(kFrameBottom)};
        l.list = {cx - px(kListHalf), px(kListTop), cx + px(kListHalf), px(kListBottom)};
        l.close = {cx + px(kCloseLeft), px(kCloseTop), cx + px(kCloseRight), px(kCloseBottom)};
        if (l.panel.x0 < 0) {
            l.panel.x0 = 0;
            l.panel.x1 = int(view_w);
            l.list.x0 = std::max(l.list.x0, px(kPad));
            l.list.x1 = std::min(l.list.x1, int(view_w) - px(kPad));
            l.close.x1 = std::min(l.close.x1, l.list.x1);
            l.close.x0 = std::min(l.close.x0, l.close.x1 - cw / 2);
        }
    }
    l.em = std::max(8, px(kTextEm));
    l.title_em = std::max(10, px(kTitleEm));
    l.row_h = std::max(draw::text_h_em(l.em) + 2, l.em * 13 / 10);
    l.time_w = old ? draw::text_w_em("00:00:00", l.em, 0.0f) + l.em : px(kRowInset);
    l.inset = old ? 0 : px(kRowInset);
    l.gap = old ? 0 : px(kRowGap);
    return l;
}

MatchLogRows MatchLogWindow::rows(const MatchLogLayout& l, const MatchLog& log) const {
    MatchLogRows out;
    const TextWidth measure = [&l](const std::string& s) { return draw::text_w_em(s, l.em, 0.0f); };
    const int width = std::max(1, l.list.w() - l.time_w - l.inset);
    for (std::size_t i = 0; i < log.lines().size(); ++i) {
        if (log.lines()[i].kind == MatchLogKind::Alert && !message_log_old()) continue;
        if (!out.all.empty()) out.height += l.gap;
        out.height += l.inset;
        bool first = true;
        for (std::string& part : wrap_text(shown_text(log.lines()[i]), width, measure)) {
            out.all.push_back({i, first, std::move(part), out.height, false});
            out.height += l.row_h;
            first = false;
        }
        if (!first) out.all.back().last = true;
        out.height += l.inset;
    }
    return out;
}

void MatchLogWindow::show_newest() {
    up_ = 0;
    dragging_ = false;
}

void MatchLogWindow::settle(const MatchLogLayout& l, const MatchLog& log, const MatchLogRows& rows) {
    const std::uint64_t fresh = log.added() - seen_;
    seen_ = log.added();
    if (up_ > 0 && fresh > 0) {
        const std::size_t n = log.lines().size();
        const std::size_t from = fresh >= n ? 0 : n - std::size_t(fresh);
        for (std::size_t i = 0; i < rows.all.size(); ++i)
            if (rows.all[i].line >= from) {
                up_ += rows.height - (i > 0 ? rows.all[i - 1].y + l.row_h + l.inset : 0);
                break;
            }
    }
    up_ = std::clamp(up_, 0, std::max(0, rows.height - l.list.h()));
}

bool MatchLogWindow::input(const render::InputState& in, const MatchLog& log) {
    if (in.quit) return false;
    if (!in.view_w || !in.view_h) return true;
    const MatchLogLayout l = match_log_layout(in.view_w, in.view_h);
    if (in.left_pressed) {
        if (inside(l.close, in.mouse_x, in.mouse_y)) return false;
        dragging_ = inside(l.list, in.mouse_x, in.mouse_y);
        drag_y_ = in.mouse_y;
    }
    const MatchLogRows all = rows(l, log);
    settle(l, log, all);
    if (in.wheel != 0.0f) up_ += (in.wheel > 0.0f ? 1 : -1) * kWheelRows * l.row_h;
    if (dragging_) {
        const int moved = int(std::lround(in.mouse_y - drag_y_));
        up_ += moved;
        drag_y_ += float(moved);
        if (!in.left_down) dragging_ = false;
    }
    settle(l, log, all);
    return true;
}

void MatchLogWindow::draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const MatchLog& log, float mouse_x,
                          float mouse_y, RetailGlue* glue, const MatchLogTexts& texts) {
    if (!view_w || !view_h || out.size() < std::size_t(view_w) * view_h * 4) return;
    const MatchLogLayout l = match_log_layout(view_w, view_h);
    const MatchLogRows all = rows(l, log);
    settle(l, log, all);
    const bool old = message_log_old();
    const auto rect = [](const HudRect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; };
    const auto or_own = [](const std::string& s, const char* own) { return s.empty() ? std::string(own) : s; };
    draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), 0, 0, 0, theme::kAlphaScrim);
    const bool framed = !old && paint_log_window(glue, view_w, view_h, out, all.all.empty() ? or_own(texts.empty, "No messages yet") : std::string(),
                                                 inside(l.close, mouse_x, mouse_y));
    if (old) {
        draw::vgrad(out, view_w, view_h, l.panel.x0, l.panel.y0, l.panel.x1, l.panel.y1, theme::kSurfaceRaised.r, theme::kSurfaceRaised.g,
                    theme::kSurfaceRaised.b, theme::kSurface.r, theme::kSurface.g, theme::kSurface.b, 255, 255);
        draw::box_a(out, view_w, view_h, l.panel.x0, l.panel.y0, l.panel.x1, l.panel.y1, theme::kBorderStrong.r, theme::kBorderStrong.g,
                    theme::kBorderStrong.b, 255);
    } else if (!framed) {
        paint_menu_frame(glue, {out, view_w, view_h}, rect(l.panel), or_own(texts.title, "Message Log"));
    }
    auto centred = [&](const HudRect& r, const std::string& s, int em, theme::Rgb c) {
        draw::text_em(out, view_w, view_h, (r.x0 + r.x1 - draw::text_w_em(s, em, 0.0f)) / 2, (r.y0 + r.y1 - draw::text_h_em(em)) / 2, s, em, 0.0f,
                      c.r, c.g, c.b);
    };
    if (old) centred({l.panel.x0, l.panel.y0, l.panel.x1, l.list.y0}, "MESSAGE LOG", l.title_em, theme::kTextHi);
    if (all.all.empty() && !framed) centred(l.list, or_own(texts.empty, "No messages yet"), l.em, theme::kTextMuted);
    const int top = all.height <= l.list.h() ? l.list.y0 : l.list.y1 - all.height + up_;
    for (std::size_t i = 0; i < all.all.size() && !old; ++i) {
        if (!all.all[i].first) continue;
        std::size_t j = i;
        while (!all.all[j].last) ++j;
        const int y0 = std::max(l.list.y0, top + all.all[i].y - l.inset), y1 = std::min(l.list.y1, top + all.all[j].y + l.row_h + l.inset);
        if (y1 <= y0) continue;
        draw::fill_a(out, view_w, view_h, l.list.x0, y0, l.list.x1, y1, theme::kSurface.r, theme::kSurface.g, theme::kSurface.b, 160);
        draw::box_a(out, view_w, view_h, l.list.x0, y0, l.list.x1, y1, theme::kBorderCtl.r, theme::kBorderCtl.g, theme::kBorderCtl.b, 255);
    }
    for (const MatchLogRow& r : all.all) {
        const int y = top + r.y;
        if (y + l.row_h > l.list.y0 && y < l.list.y1) {
            const MatchLogLine& line = log.lines()[r.line];
            const theme::Rgb c = ink_of(line.kind);
            if (r.first && old)
                draw::text_em(out, view_w, view_h, l.list.x0, y, hud_clock_text(line.tick / sim::World::kTicksPerSecond), l.em, 0.0f,
                              theme::kTextMuted.r, theme::kTextMuted.g, theme::kTextMuted.b, l.list.x0, l.list.y0, l.list.x1, l.list.y1);
            draw::text_em(out, view_w, view_h, l.list.x0 + l.time_w, y, r.text, l.em, 0.0f, c.r, c.g, c.b, l.list.x0, l.list.y0, l.list.x1,
                          l.list.y1);
            if (r.first && !old && line.ink >= 0) {
                std::size_t n = 0;
                while (n < line.who.size() && n < r.text.size() && line.who[n] == r.text[n]) ++n;
                draw::text_em(out, view_w, view_h, l.list.x0 + l.time_w, y, r.text.substr(0, n), l.em, 0.0f, std::uint8_t(line.ink >> 16),
                              std::uint8_t(line.ink >> 8), std::uint8_t(line.ink), l.list.x0, l.list.y0, l.list.x1, l.list.y1);
            }
        }
    }
    const bool hot = inside(l.close, mouse_x, mouse_y);
    if (framed) return;
    if (!old) {
        ui::FrameLook look;
        look.hover = hot ? 1.0f : 0.0f;
        paint_menu_button(glue, {out, view_w, view_h}, rect(l.close), or_own(texts.close, "Close"), look);
        return;
    }
    draw::vgrad(out, view_w, view_h, l.close.x0, l.close.y0, l.close.x1, l.close.y1, theme::kMenuBtnTop.r, theme::kMenuBtnTop.g,
                theme::kMenuBtnTop.b, theme::kMenuBtnBottom.r, theme::kMenuBtnBottom.g, theme::kMenuBtnBottom.b, 255, 255);
    const theme::Rgb edge = hot ? theme::kAccent : theme::kBorderCtl;
    draw::box_a(out, view_w, view_h, l.close.x0, l.close.y0, l.close.x1, l.close.y1, edge.r, edge.g, edge.b, 255);
    centred(l.close, "CLOSE", l.em, hot ? theme::kTextHi : theme::kTextBody);
}

bool MeleeGame::message_log_available() const { return replay_drive_ || outcome_ == MatchResult::Outcome::Ongoing || !message_log_old(); }

bool MeleeGame::open_message_log() {
    if (!message_log_available()) return false;
    HudMenuUi& m = hud_ui_.menu;
    m.help_open = m.social_open = m.chat_panel_open = false;
    hud_ui_.chat.open = false;
    hud_ui_.chat.buffer.clear();
    cancel_pending_modal();
    m.message_log_open = true;
    if (!message_log_old()) {
        pause_menu_open_ = false;
        ctx_.clock.set_paused(true);
    }
    message_log_window_.show_newest();
    return true;
}

bool MeleeGame::message_log_input(const render::InputState& in) {
    bool& open = hud_ui_.menu.message_log_open;
    if (!open) return false;
    open = message_log_window_.input(in, match_log_);
    if (!open && !message_log_old()) ctx_.clock.set_paused(hud_ui_.menu.paused_by_key);
    return true;
}

void MeleeGame::message_log_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (shell_covers_menu_ || !hud_ui_.menu.message_log_open) return;
    if (!help_glue_ && ui_store_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
    MatchLogTexts texts;
    texts.title = chat_text("UI/MessageLog");
    texts.empty = chat_text("UI/NoMessages");
    texts.close = chat_text("UI/GameMenuClose_Control");
    if (!help_glue_) return message_log_window_.draw(view_w, view_h, out, match_log_, mouse_x_, mouse_y_, nullptr, texts);
    const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
    message_log_window_.draw(view_w, view_h, out, match_log_, mouse_x_, mouse_y_, help_glue_.get(), texts);
}

void MeleeGame::message_log_chat(int player, ChatRecipient to, const std::string& text) {
    const bool all = to == ChatRecipient::All;
    std::string channel = chat_text(all ? "UI/ChatHelpTooltipAll" : "UI/ChatHelpTooltipAllies");
    channel = channel.substr(0, channel.find('%'));
    while (!channel.empty() && std::string(" (:[").find(channel.back()) != std::string::npos) channel.pop_back();
    if (channel.empty()) channel = all ? "All" : "Allies";
    if (player < 0) channel.clear();
    const std::array<float, 4> c = team_colour_for(cat_, player, false);
    const auto byte = [](float v) { return int(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    match_log_.add(MatchLogKind::Chat, world_.tick(), chat_sender_name(player), text, message_log_old() ? std::string() : channel,
                   c[3] < 0.0f ? -1 : byte(c[0]) << 16 | byte(c[1]) << 8 | byte(c[2]));
}

void MeleeGame::message_log_captions() {
    if (mission_view_.text) match_log_.see_captions(world_.tick(), mission_view_.text(world_.tick()));
}

void MeleeGame::message_log_forward() {
    const float dt_s = 1.0f / float(sim::World::kTicksPerSecond);
    sound_.alerts.observe(world_, messages_, dt_s);
    for (const sim::World::ResourceEmptyEvent& e : world_.take_resource_empty_events())
        if (cfg_.human_player >= 0 && e.player == cfg_.human_player) messages_.emit(MsgZone::Alert, resource_empty_text(e.is_gas));
    messages_.advance(dt_s);
    message_log_captions();
}

}

#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/app/hud_layout.hpp"
#include "omc/app/label_look.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_hotkeys.hpp"
#include "omc/data/catalog.hpp"
#include "omc/ui/layout.hpp"

namespace omc::app {

namespace {

bool chat_old() {
    static const bool kOld = std::getenv("OMC_CHAT_BAR_OLD") != nullptr;
    return kOld;
}

void pop_utf8(std::string& s) {
    while (!s.empty()) {
        const unsigned char c = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((c & 0xC0u) != 0x80u) break;
    }
}

std::string strip_tags(const std::string& s) {
    std::string out;
    bool tag = false;
    for (char ch : s) {
        if (ch == '<') tag = true;
        else if (ch == '>') tag = false;
        else if (!tag) out.push_back(ch);
    }
    return out;
}

void replace_token(std::string& s, const std::string& token, const std::string& with) {
    const std::size_t at = s.find(token);
    if (at != std::string::npos) s.replace(at, token.size(), with);
}

}

bool MeleeGame::hud_chat_on_button(const HudPress& p) {
    (void)p;
    return false;
}

bool MeleeGame::human_has_ally() const {
    if (cfg_.human_player < 0) return false;
    for (std::size_t p = 0; p < layout_.players.size(); ++p)
        if (int(p) != cfg_.human_player && world_.are_allied(cfg_.human_player, std::int32_t(p))) return true;
    return false;
}

void MeleeGame::set_player_name(int player, const std::string& name) {
    if (player < 0 || player >= 16) return;
    if (player_names_.size() <= std::size_t(player)) player_names_.resize(std::size_t(player) + 1);
    player_names_[std::size_t(player)] = name;
}

std::string MeleeGame::chat_sender_name(int player) const {
    if (player < 0) return {};
    if (player >= 0 && std::size_t(player) < player_names_.size() && !player_names_[std::size_t(player)].empty())
        return player_names_[std::size_t(player)];
    return "Player " + std::to_string(player + 1);
}

void MeleeGame::hud_chat_send(int player, ChatRecipient to, const std::string& text) {
    if (text.empty()) return;
    message_log_chat(player, to, text);
    if (player == cfg_.human_player && mission_view_.hooks.input) mission_input({MissionInputKind::Chat, 0, 0, text});
    HudChatUi& c = hud_ui_.chat;
    float ttl = 15.0f;
    int cap = 16;
    if (hud_authored_ && hud_authored_->chat_timing.ok()) {
        ttl = hud_authored_->chat_timing.duration_ms / 1000.0f;
        if (hud_authored_->chat_timing.max_messages > 0) cap = hud_authored_->chat_timing.max_messages;
    }
    HudChatUi::Line l;
    l.player = player;
    l.recipient = to;
    l.text = text;
    l.ttl_s = l.ttl0_s = ttl;
    c.lines.push_back(std::move(l));
    while (int(c.lines.size()) > cap) c.lines.erase(c.lines.begin());
}

bool MeleeGame::hud_chat_keys(const render::InputState& in) {
    if (chat_old() || cfg_.human_player < 0 || !cat_ || cat_->hotkeys().empty()) return false;
    HudChatUi& c = hud_ui_.chat;
    if (!mission_view_.presentation.hud_drawn()) {
        c.open = false;
        return false;
    }
    const data::StringTable& hk = cat_->hotkeys();
    if (!c.open) {
        if (pause_menu_open_) return false;
        const bool all = ui_hotkey_fires(hk, "ChatAll", in);
        const bool allies = !all && ui_hotkey_fires(hk, "ChatAllies", in);
        const bool def = !all && !allies && ui_hotkey_fires(hk, "ChatDefault", in);
        if (!all && !allies && !def) return false;
        c.open = true;
        c.buffer.clear();
        if (all || allies) {
            c.recipient = all ? ChatRecipient::All : ChatRecipient::Allies;
            c.recipient_chosen = true;
        } else if (!c.recipient_chosen) {
            c.recipient = human_has_ally() ? ChatRecipient::Allies : ChatRecipient::All;
        }
        return true;
    }
    if (in.quit || ui_hotkey_fires(hk, "ChatCancel", in)) {
        c.open = false;
        c.buffer.clear();
        return true;
    }
    for (const std::string& t : in.key_tokens)
        if (t == "Backspace") pop_utf8(c.buffer);
    for (const std::string& t : in.key_again)
        if (t == "Backspace") pop_utf8(c.buffer);
    if (ui_hotkey_fires(hk, "ChatRecipient", in)) {
        c.recipient = c.recipient == ChatRecipient::All && human_has_ally() ? ChatRecipient::Allies : ChatRecipient::All;
        c.recipient_chosen = true;
    }
    for (char ch : in.text)
        if (static_cast<unsigned char>(ch) >= 0x20u && ch != 0x7F) c.buffer.push_back(ch);
    if (ui_hotkey_fires(hk, "ChatSend", in)) {
        hud_chat_send(cfg_.human_player, c.recipient, c.buffer);
        c.buffer.clear();
        c.open = false;
    }
    return true;
}

void MeleeGame::hud_chat_tick(float dt_s) {
    std::vector<HudChatUi::Line>& lines = hud_ui_.chat.lines;
    const float fade_s = hud_authored_ ? hud_authored_->chat_timing.fade_ms / 1000.0f : 0.0f;
    for (HudChatUi::Line& l : lines) l.ttl_s -= dt_s;
    lines.erase(std::remove_if(lines.begin(), lines.end(), [fade_s](const HudChatUi::Line& l) { return l.ttl_s + fade_s <= 0.0f; }),
                lines.end());
}

std::string MeleeGame::chat_text(const char* key) const {
    if (!cat_) return {};
    const std::string* s = cat_->strings().find(key);
    return s ? strip_tags(*s) : std::string();
}

void MeleeGame::hud_chat_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out,
                              const std::function<void(const IconAtlas::Icon&, int, int, int, int)>& blit) {
    if (chat_old() || !hud_authored_ || !view_h) return;
    const HudChatUi& c = hud_ui_.chat;
    if (!c.open) return;
    const HudAuthoredRects& ar = *hud_authored_;
    const double sc = double(view_h) / double(ref_height());
    auto X = [&](float v) { return int(double(v) * sc + 0.5); };
    const int race = human_race();
    const int saved_px = draw::forced_font_px();
    auto px_of = [&](const LabelLook& l) { return std::max(6, int(double(l.height > 0 ? l.height : 16) * sc + 0.5)); };
    auto text_at = [&](const LabelLook& l, int x, int y, const std::string& s, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        draw::set_forced_font_px(px_of(l));
        const FaceScope f(style_face(l.font));
        const ShadowScope sh(l, sc);
        draw::text(out, view_w, view_h, x, y, s, 1, r, g, b);
        return draw::text_w(s, 1);
    };
    last_chat_line_rows_.clear();
    last_chat_bar_drawn_ = false;
    if (c.open && ar.chat_bar_bg.ok() && cat_ && ui_store_) {
        const std::string sfx = ui::layout_race_suffix(race);
        const int bx0 = X(ar.chat_bar_bg.x0), by0 = X(ar.chat_bar_bg.y0), bx1 = X(ar.chat_bar_bg.x1), by1 = X(ar.chat_bar_bg.y1);
        const std::string bg = cat_->resolve_asset("@@@UI/Game_Console_Chat_Background", sfx);
        const IconAtlas::Icon* tex = bg.empty() || bg[0] == '@' ? nullptr : &icons_.get(*ui_store_, bg.c_str());
        if (tex && tex->ok()) {
            const std::array<IconAtlas::Icon, 9>& pc = hud_border_pieces(bg, *tex);
            const int d = std::max(1, std::min(X(float(tex->w / 4)), std::min(bx1 - bx0, by1 - by0) / 2));
            blit(pc[8], bx0 + d, by0 + d, bx1 - d, by1 - d);
            blit(pc[4], bx0, by0 + d, bx0 + d, by1 - d);
            blit(pc[5], bx1 - d, by0 + d, bx1, by1 - d);
            blit(pc[6], bx0 + d, by0, bx1 - d, by0 + d);
            blit(pc[7], bx0 + d, by1 - d, bx1 - d, by1);
            blit(pc[0], bx0, by0, bx0 + d, by0 + d);
            blit(pc[1], bx1 - d, by0, bx1, by0 + d);
            blit(pc[2], bx0, by1 - d, bx0 + d, by1);
            blit(pc[3], bx1 - d, by1 - d, bx1, by1);
            last_chat_bar_drawn_ = true;
        }
        if (ar.chat_recipient_image.ok()) {
            const std::string icon = cat_->resolve_asset(c.recipient == ChatRecipient::All ? "@@UI/ChatRecipientAll" : "@@UI/ChatRecipientAllies", sfx);
            if (!icon.empty() && icon[0] != '@')
                blit(icons_.get(*ui_store_, icon.c_str()), X(ar.chat_recipient_image.x0), X(ar.chat_recipient_image.y0),
                     X(ar.chat_recipient_image.x1), X(ar.chat_recipient_image.y1));
        }
        int edit_x = ar.chat_edit.ok() ? X(ar.chat_edit.x0) : bx0;
        if (ar.chat_recipient_label.ok()) {
            const LabelLook rl = hud_.look(ctx_, ar.style_chat_recipient, race);
            std::string who = chat_text(c.recipient == ChatRecipient::All ? "UI/ChatHelpTooltipAll" : "UI/ChatHelpTooltipAllies");
            replace_token(who, "%allHotkey%", "");
            replace_token(who, "%alliesHotkey%", "");
            const int rx = X(ar.chat_recipient_label.x0);
            const int ry = (X(ar.chat_recipient_label.y0) + X(ar.chat_recipient_label.y1) - px_of(rl)) / 2;
            if (!who.empty()) edit_x = std::max(edit_x, rx + text_at(rl, rx, ry, who + ":", rl.r, rl.g, rl.b) + X(5.0f));
        }
        const LabelLook el = hud_.look(ctx_, ar.style_chat_bar, race);
        const int ey0 = ar.chat_edit.ok() ? X(ar.chat_edit.y0) : by0;
        const int ey1 = ar.chat_edit.ok() ? X(ar.chat_edit.y1) : by1;
        const int ty = (ey0 + ey1 - px_of(el)) / 2;
        const int w = text_at(el, edit_x, ty, c.buffer, el.r, el.g, el.b);
        if ((int(clock_ms_ / 500.0) & 1) == 0)
            draw::fill(out, view_w, view_h, edit_x + w + 1, ty, edit_x + w + 2, ty + px_of(el), el.r, el.g, el.b, 255);
        if (ar.chat_help.ok()) {
            const LabelLook hl = hud_.look(ctx_, ar.style_chat_help, race);
            std::string help = chat_text("UI/ChatCycle");
            const std::string* spec = cat_->hotkeys().find("UI/Hotkey/ChatRecipient");
            replace_token(help, "%chatRecipientHotkey%", spec ? *spec : std::string());
            if (!help.empty()) text_at(hl, X(ar.chat_help.x0), X(ar.chat_help.y0), help, hl.r, hl.g, hl.b);
        }
    }
    draw::set_forced_font_px(saved_px);
}

}

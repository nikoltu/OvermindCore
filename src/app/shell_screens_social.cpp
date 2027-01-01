#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/match_leave.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool social_old() {
    static const bool old = std::getenv("OMC_SOCIAL_OLD") != nullptr;
    return old;
}

namespace {

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

Rect glue_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

const theme::Rgb kLine{22, 90, 160};
const theme::Rgb kPale{140, 200, 255};

void panel_box(Ui& ui, const Rect& r) {
    ui.fill(r, theme::Rgb{2, 8, 18}, 240);
    ui.edge(r, kLine, 1.0f);
}

struct Spots {
    Rect social, clubs, chat, emoticon;
    bool ok = false;
};

Spots chat_bar_spots(Ui& ui, ShellCtx& ctx) {
    Spots s;
    RetailGlue* rg = ctx.retail();
    if (!rg) return s;
    const RetailGlue::Scene* fg = rg->scene("ScreenForegroundSC2/ScreenForegroundSC2", ui.view_w(), ui.view_h());
    if (!fg) return s;
    const int social = rg->find(*fg, "SocialButton"), clubs = rg->find(*fg, "ClubListButton"), chat = rg->find(*fg, "ChatEditBoxFrame"), emo = rg->find(*fg, "EmoticonButton");
    if (social < 0 || clubs < 0 || chat < 0 || emo < 0) return s;
    s.social = glue_rect(rg->hit_rect(*fg, social));
    s.clubs = glue_rect(rg->hit_rect(*fg, clubs));
    s.chat = glue_rect(rg->hit_rect(*fg, chat));
    s.emoticon = glue_rect(rg->hit_rect(*fg, emo));
    s.ok = true;
    return s;
}

void close_x(Ui& ui, const Rect& r, const std::string& id, int& open) {
    Opts o;
    o.hint = "Close.";
    Ui::BareLook bl;
    if (ui.bare_button(id, r, "Close", o, &bl)) open = 0;
    const int cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2, d = std::max(2, r.w() / 4);
    const theme::Rgb c = bl.hover > 0.1f ? v2::kTextHi : theme::Rgb{120, 170, 220};
    ui.text(Rect{cx - d * 2, cy - d * 2, cx + d * 2, cy + d * 2}, "x", v2::kBody, c, Align::Centre);
}

void friends_panel(Ui& ui, ShellCtx& ctx, int& open) {
    UiState& st = ui.state();
    const Rect box = ui.at(rp(1238, 203, 292, 645));
    panel_box(ui, box);
    ui.publish_region("social/friends", box, "FRIENDS");
    std::string name = ctx.settings.get(ShellSettings::kProfileNameKey);
    if (name.empty()) name = "PLAYER";
    ui.text(ui.at(rp(1248, 207, 230, 24)), name, v2::kBody, v2::kTextHi);
    close_x(ui, ui.at(rp(1502, 209, 26, 22)), "social/friends/close", open);
    int& status = st.num["social/status"];
    Opts so;
    so.enabled = false;
    so.hint = "Your status is shared when you are connected.";
    so.why_disabled = "Not connected.";
    ui.dropdown("social/status", ui.at(rp(1245, 232, 178, 18)), {"Offline", "Available", "Away", "Busy"}, status, so);
    std::string broadcast;
    Opts bo;
    bo.enabled = false;
    bo.why_disabled = "Not connected.";
    ui.text_field("social/broadcast", ui.at(rp(1245, 255, 278, 22)), broadcast, 64, "Broadcast to friends", bo);
    const Rect head = ui.at(rp(1247, 289, 266, 28));
    ui.fill(head, theme::Rgb{6, 26, 56}, 255);
    ui.edge(head, kLine, 1.0f);
    ui.text(Rect{head.x0 + ui.px(rp(0, 0, 30, 0).w), head.y0, head.x1, head.y1}, "Friends", v2::kSmall, v2::kTextHi);
    ui.text(ui.at(rp(1247, 360, 266, 20)), "No friends to show", v2::kBody, v2::kTextHi, Align::Centre);
    ui.text(ui.at(rp(1247, 384, 266, 20)), "Friends appear here when you are connected.", v2::kSmall, kPale, Align::Centre);
    Opts ao;
    ao.hint = "Add a friend by player tag or email.";
    if (ui.button("social/add_friend", ui.at(rp(1245, 815, 278, 26)), "Add Friend", ButtonKind::Normal, ao)) {
        st.num["social/add"] = 1;
        st.str["social/add_text"].clear();
        ui.open_modal("social/add_dialog");
    }
}

void groups_panel(Ui& ui, int& open) {
    UiState& st = ui.state();
    const Rect box = ui.at(rp(1238, 203, 292, 645));
    panel_box(ui, box);
    ui.publish_region("social/groups", box, "GROUPS");
    int& tab = st.num["social/groups_tab"];
    ui.tabs("social/groups_tabs", ui.at(rp(1243, 213, 250, 24)), {"GROUPS", "EVENTS"}, tab);
    close_x(ui, ui.at(rp(1502, 213, 26, 22)), "social/groups/close", open);
    const Rect info = ui.at(rp(1243, 245, 282, 60));
    ui.fill(info, theme::Rgb{4, 14, 30}, 255);
    ui.text(info, tab == 0 ? "You are not a member of a clan" : "No events", v2::kSmall, theme::Rgb{90, 130, 180}, Align::Centre);
    ui.text(ui.at(rp(1247, 360, 276, 20)), tab == 0 ? "No groups to show" : "No events to show", v2::kBody, v2::kTextHi, Align::Centre);
    ui.text(ui.at(rp(1247, 384, 276, 20)), "Groups and events need a connection.", v2::kSmall, kPale, Align::Centre);
    Opts o;
    o.enabled = false;
    o.why_disabled = "Not connected.";
    ui.button("social/groups/find", ui.at(rp(1245, 815, 137, 26)), "Find", ButtonKind::Normal, o);
    ui.button("social/groups/create", ui.at(rp(1389, 815, 137, 26)), "Create", ButtonKind::Normal, o);
}

void add_dialog(Ui& ui, UiState& st) {
    if (!st.num["social/add"]) return;
    if (!ui.modal_begin("social/add_dialog", ui.at(rp(489, 353, 562, 242)), "ADD FRIEND")) {
        st.num["social/add"] = 0;
        return;
    }
    ui.text(ui.at(rp(500, 420, 540, 20)), "Enter an email address or player tag", v2::kSmall, kPale, Align::Centre);
    ui.text_field("social/add_text", ui.at(rp(612, 455, 313, 38)), st.str["social/add_text"], 64, "", Opts{});
    Opts so;
    so.enabled = false;
    so.why_disabled = "Not connected.";
    so.hint = "Needs a connection.";
    ui.button("social/add_send", ui.at(rp(564, 527, 195, 38)), "SEND REQUEST", ButtonKind::Primary, so);
    Opts co;
    co.hint = "Esc";
    if (ui.button("social/add_cancel", ui.at(rp(779, 527, 195, 38)), "CANCEL", ButtonKind::Normal, co)) st.num["social/add"] = 0;
    ui.modal_end();
    if (!st.num["social/add"]) ui.close_modal();
}

void chat_window(Ui& ui, UiState& st) {
    if (!st.num["social/chat"]) return;
    const Rect box = ui.at(rp(846, 503, 392, 346));
    panel_box(ui, box);
    ui.publish_region("social/chat", box, "CHAT");
    const Rect head = ui.at(rp(846, 503, 392, 30));
    ui.fill(head, theme::Rgb{6, 26, 56}, 255);
    ui.text(Rect{head.x0 + ui.px(rp(0, 0, 34, 0).w), head.y0, head.x1, head.y1}, "All Chat", v2::kSmall, v2::kTextHi);
    ui.text(ui.at(rp(861, 808, 370, 20)), "Not connected. Chat is available online.", v2::kSmall, kPale);
}

void emoticon_panel(Ui& ui, UiState& st) {
    if (!st.num["social/emoticons"]) return;
    const Rect box = ui.at(rp(846, 503, 392, 346));
    panel_box(ui, box);
    ui.publish_region("social/emoticons", box, "EMOTICONS");
    ui.text(ui.at(rp(861, 515, 360, 24)), "Emoticons", v2::kH3, v2::kTextHi);
    for (int i = 0; i < 40; ++i) {
        const Rect r = ui.at(rp(861.0f + 44.0f * float(i % 8), 552.0f + 44.0f * float(i / 8), 40, 40));
        ui.fill(r, theme::Rgb{4, 14, 30}, 255);
        ui.edge(r, theme::Rgb{14, 50, 100}, 1.0f);
    }
    ui.text(ui.at(rp(846, 790, 392, 20)), "No emoticon packs owned", v2::kSmall, kPale, Align::Centre);
}

}  // namespace

void social_overlay(Ui& ui, ShellCtx& ctx) {
    if (social_old() || ctx.retail() == nullptr || (!ui.chat_bar_drawn && !result_bar_old())) return;
    const Spots sp = chat_bar_spots(ui, ctx);
    if (!sp.ok) return;
    UiState& st = ui.state();
    int& open = st.num["social/panel"];
    const auto toggle = [&](const char* id, const Rect& r, int value, const char* hint) {
        Opts o;
        o.hint = hint;
        if (ui.bare_button(id, r, id, o, nullptr)) open = open == value ? 0 : value;
    };
    toggle("social/button", sp.social, 1, "Friends.");
    toggle("social/clubs_button", sp.clubs, 2, "Groups and events.");
    Opts co;
    co.hint = "Chat (Enter).";
    if (ui.bare_button("social/chat_button", sp.chat, "Chat", co, nullptr)) {
        st.num["social/chat"] = !st.num["social/chat"];
        st.num["social/emoticons"] = 0;
    }
    Opts eo;
    eo.hint = "Emoticons.";
    if (ui.bare_button("social/emoticon_button", sp.emoticon, "Emoticons", eo, nullptr)) {
        st.num["social/emoticons"] = !st.num["social/emoticons"];
        st.num["social/chat"] = st.num["social/emoticons"] ? 1 : st.num["social/chat"];
    }
    if (st.num["social/emoticons"]) emoticon_panel(ui, st);
    else chat_window(ui, st);
    if (open == 1) friends_panel(ui, ctx, open);
    else if (open == 2) groups_panel(ui, open);
    add_dialog(ui, st);
}

}  // namespace omc::app::shell

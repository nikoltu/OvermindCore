#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/shell_page.hpp"

namespace omc::app::shell {

bool lobby_glue_old() {
    static const bool old = std::getenv("OMC_LOBBY_GLUE_OLD") != nullptr;
    return old;
}

namespace {

Rect px_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

bool is_blur(const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage"; }

}

bool lobby_glue_layout(Ui& ui, ShellCtx& ctx) {
    if (lobby_glue_old()) return false;
    RetailGlue* rg = ctx.retail();
    if (!rg) return false;
    const RetailGlue::Scene* s = rg->scene("ScreenBattleLobby/ScreenBattleLobby", ui.view_w(), ui.view_h());
    if (!s) return false;
    const int window = rg->find(*s, "ExtendedExperienceBG");
    const int slots = rg->find(*s, "LobbyPlayerSlotsFrame");
    const int options = rg->find(*s, "LobbyMatchOptionsFrame");
    const int info = rg->find(*s, "LobbyGameInfoContainer");
    const int start = rg->find(*s, "StartButton", "ScreenBattleLobby");
    int info_bg = -1, box_bg = -1;
    for (std::size_t j = 0; j < s->frames.size(); ++j) {
        if (s->frames[j].name != "GameInfoBackground") continue;
        if (info_bg < 0) info_bg = int(j);
        else if (box_bg < 0) box_bg = int(j);
    }
    if (window < 0 || slots < 0 || options < 0 || info < 0 || start < 0 || info_bg < 0 || box_bg < 0) return false;
    const Rect slot_r = px_rect(rg->px_rect(*s, slots));
    const Rect opt_r = px_rect(rg->px_rect(*s, options));
    const Rect info_r = px_rect(rg->px_rect(*s, info));
    const Rect box_r = px_rect(rg->px_rect(*s, box_bg));
    const Rect start_r = px_rect(rg->px_rect(*s, start));
    const float k = s->scale();
    const int pad = int(std::lround(16.0f * k));
    const bool wide = ui.view_w() * 9 > ui.view_h() * 16 + ui.view_h() / 4;
    const auto even = [wide](const layout::R& src, const Rect& dst) { return Ui::Remap{src, wide ? centred_box(src, dst) : dst, true}; };
    ui.remap({even(layout::R{720.0f, 120.0f, 770.0f, 970.0f}, Rect{slot_r.x0 + pad, slot_r.y0 + pad, slot_r.x1 - pad, slot_r.y1 - pad}),
              Ui::Remap{layout::R{40.0f, 120.0f, 680.0f, 990.0f}, Rect{opt_r.x0 + pad, opt_r.y0 + pad, opt_r.x1 - pad, box_r.y1 - pad}},
              even(layout::R{1500.0f, 120.0f, 580.0f, 560.0f}, Rect{info_r.x0 + pad, info_r.y0 + pad, info_r.x1 - pad, info_r.y1 - pad}),
              Ui::Remap{layout::R{1500.0f, 690.0f, 580.0f, 290.0f}, Rect{info_r.x0 + pad, box_r.y0 + pad, box_r.x1 - pad, box_r.y1 - pad}},
              Ui::Remap{layout::s20_skirmish_setup::kStartGame, start_r}});
    ui.publish_region("lobby/slots", slot_r);
    ui.publish_region("lobby/maps", opt_r);
    ui.publish_region("lobby/info", info_r);
    ui.publish_region("lobby/start", start_r);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const auto skip = [](const ui::SolvedFrame& f) { return is_blur(f); };
        rg->paint(*s, *out, ui.view_w(), ui.view_h(), nullptr, skip, window);
        const int slot_bg = rg->find(*s, "BackgroundImage", "LobbyPlayerSlotsFrame");
        if (slot_bg >= 0) rg->paint(*s, *out, ui.view_w(), ui.view_h(), nullptr, skip, slot_bg);
        rg->paint(*s, *out, ui.view_w(), ui.view_h(), nullptr, skip, info_bg);
    }
    return true;
}

}

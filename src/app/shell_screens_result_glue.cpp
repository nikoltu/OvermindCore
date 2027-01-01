#include "omc/app/shell_screens.hpp"

#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/app/match_leave.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

bool result_dialog_old() {
    static const bool old = std::getenv("OMC_RESULT_DIALOG_OLD") != nullptr;
    return old;
}

namespace {

Rect px_to_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

const char* skin_of(Race r) { return r == Race::Protoss ? "Prot" : (r == Race::Zerg ? "Zerg" : "Terr"); }

}

bool screen_result_dialog(Ui& ui, ShellCtx& ctx) {
    if (!leave_dialog_old()) return screen_result_windows(ui, ctx);
    const ShellCtx::ResultView v = ctx.result();
    RetailGlue* rg = ctx.retail();
    if (!v.decided || !rg) return false;
    const std::string prev_skin = rg->skin();
    rg->set_skin(skin_of(v.race[0]));
    const RetailGlue::Scene* base = rg->scene("GameResultDialog/GameResultDialogTemplate", ui.view_w(), ui.view_h());
    if (!base) {
        rg->set_skin(prev_skin);
        return false;
    }
    RetailGlue::Scene s = *base;
    const int quit = rg->find(s, "QuitButton");
    const std::string quit_text = rg->text(v.victory || v.draw ? "@UI/GameResultDialog/ScoreScreen" : "@UI/GameResultDialog/Quit");
    if (quit >= 0) {
        for (std::size_t j = std::size_t(quit) + 1; j < s.frames.size() && s.frames[j].depth > s.frames[std::size_t(quit)].depth; ++j) {
            if (s.frames[j].name == "Label") {
                s.frames[j].text = quit_text;
                s.props[j].has_text = true;
            }
            if (s.frames[j].name == "NormalImage") s.props[j].layer[0].texture = "@UI/GameResultButtonNormal";
            if (s.frames[j].name == "HoverImage") s.props[j].layer[0].texture = "@UI/GameResultButtonHover";
        }
    }
    std::map<std::string, ui::FrameLook> looks;
    if (quit >= 0) {
        Opts o;
        o.hint = quit_text;
        Ui::BareLook bl;
        const Rect r = px_to_rect(rg->hit_rect(s, quit));
        if (ui.bare_button("result/score_screen", r, quit_text, o, &bl)) ctx.close_result_dialog();
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        looks["QuitButton"] = lk;
        ui.focus_outline(r, bl.focused);
    }
    ui.publish_region("result/dialog", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, v.victory ? "VICTORY" : v.draw ? "DRAW" : "DEFEAT");
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const std::string word = rg->text(v.victory ? "@UI/Text/Victory" : v.draw ? "@UI/Text/Tie" : "@UI/Text/Defeat");
        const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
        const float mid = float(ui.view_h()) * 0.5f;
        const int y0 = int(std::lround(mid - 160.0f * k)), y1 = int(std::lround(mid + 40.0f * k));
        const ui::FrameLook none;
        rg->draw_label(*out, ui.view_w(), ui.view_h(), 0, y0, int(ui.view_w()), y1, word.empty() ? (v.victory ? "VICTORY!" : v.draw ? "DRAW!" : "DEFEAT!") : word,
                       "VictoryPanelVictory", k, none, 1.0f);
        rg->paint(s, *out, ui.view_w(), ui.view_h(),
                  [&looks](const std::string& owner) {
                      auto it = looks.find(owner);
                      if (it != looks.end()) return it->second;
                      return ui::FrameLook{};
                  },
                  [](const ui::SolvedFrame& f) {
                      return f.name == "ConvertToReplayButton" || f.name == "ReturnToGameButton" || f.name == "FlashFrame";
                  });
    }
    rg->set_skin(prev_skin);
    return true;
}

}

#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace {

bool stub(Ui& ui, ShellCtx& ctx, const char* title) {
    chrome(ui, ctx, title, menu_chrome_flags(true));
    return true;
}

}

bool screen_coop_missions(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "CO-OP MISSIONS"); }
bool screen_friends(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "FRIENDS"); }
bool screen_challenges(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "CHALLENGES"); }
bool screen_archives(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "ARCHIVES"); }
bool screen_achievements(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "ACHIEVEMENTS"); }
bool screen_ladders(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "LADDERS"); }
bool screen_match_history(Ui& ui, ShellCtx& ctx) { return stub(ui, ctx, "MATCH HISTORY"); }

}

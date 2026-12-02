#include <cstdlib>

#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool data_setup_old() {
    static const bool old = std::getenv("OMC_DATA_SETUP_OLD") != nullptr;
    return old;
}

static bool data_continue_old() {
    static const bool old = std::getenv("OMC_DATA_CONTINUE_OLD") != nullptr;
    return old;
}

bool folder_buttons_old() {
    static const bool old = std::getenv("OMC_FOLDER_BUTTONS_OLD") != nullptr;
    return old;
}

bool screen_data_setup(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "GAME FOLDER", menu_chrome_flags(true), "ESC Back");
    const int vw = int(ui.view_w()), vh = int(ui.view_h());
    const int pw = std::min(vw - ui.px(80.0f), ui.px(900.0f));
    const int ph = ui.px(420.0f);
    const Rect panel{(vw - pw) / 2, std::max(ui.px(120.0f), (vh - ph) / 2), (vw + pw) / 2, std::max(ui.px(120.0f), (vh - ph) / 2) + ph};
    ui.panel(panel, "Game data");
    const int pad = ui.px(28.0f), lh = ui.px(32.0f);
    int y = panel.y0 + ui.px(76.0f);
    const auto line = [&](const std::string& id, const std::string& text, theme::Type role, theme::Rgb c) {
        const Rect r{panel.x0 + pad, y, panel.x1 - pad, y + lh};
        ui.text(r, text, role, c);
        ui.publish_region(id, r, text);
        y += lh;
    };
    line("data/intro", "The client reads the game data from your own installed copy.", v2::kBody, v2::kTextBody);
    line("data/intro2", "Pick the folder of that installation, the one that contains SC2Data.", v2::kSmall, v2::kTextBody);
    y += ui.px(12.0f);
    const std::string root = ctx.settings.get("install_root");
    const ShellCtx::GameData g = ctx.game_data();
    line("data/folder", "Folder: " + (root.empty() ? std::string("Not set") : root), v2::kBody, v2::kTextHi);
    line("data/build",
         g.version.empty() ? std::string("Build: unknown") : "Build: " + g.version + (g.verified ? "  -  verified" : "  -  unverified build"),
         v2::kSmall, g.version.empty() ? v2::kTextMuted : (g.verified ? v2::kOk : v2::kWarn));
    y += ui.px(12.0f);
    UiState& st = ui.state();
    const std::string& note = st.str["data/note"];
    if (!note.empty()) line("data/note", note, v2::kSmall, v2::kWarn);
    const int by = panel.y1 - ui.px(84.0f);
    if (ctx.has_game_folder_picker()) {
        Opts o;
        o.hint = "Choose another game folder. It is used the next time the client starts.";
        if (ui.button("data/pick", Rect{panel.x0 + pad, by, panel.x0 + pad + ui.px(320.0f), by + ui.px(52.0f)}, "Choose game folder...", ButtonKind::Normal, o))
            st.str["data/note"] = ctx.pick_game_folder();
    }
    const bool from_options = !data_continue_old() && ctx.router.contains(ScreenId::Options);
    if (from_options) {
        Opts o;
        o.trigger = "BackButton";
        o.hint = "Go back to the options.";
        if (ctx.router.edge_for("BackButton") &&
            ui.button("data/back", Rect{panel.x1 - pad - ui.px(240.0f), by, panel.x1 - pad, by + ui.px(52.0f)}, "Back", ButtonKind::Normal, o))
            ctx.router.follow("BackButton");
    } else if (ctx.router.edge_for("ContinueButton") && !root.empty()) {
        Opts o;
        o.trigger = "ContinueButton";
        o.hint = "Use this folder and start.";
        if (ui.button("ContinueButton", Rect{panel.x1 - pad - ui.px(240.0f), by, panel.x1 - pad, by + ui.px(52.0f)}, "Continue", ButtonKind::Primary, o))
            ctx.router.follow("ContinueButton");
    }
    toasts(ui, ctx);
    return true;
}

}

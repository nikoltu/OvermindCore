
#include "omc/app/front_end.hpp"
#include "omc/app/menu_ahead.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/player_files.hpp"
#include "omc/app/shell_glue_skin.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app {

FrontEnd::~FrontEnd() {
    story_leave();
    backdrop_.ahead.reset();
    if (draw::active_font() == &host_.overlay_font || draw::active_font() == &host_.overlay_font_ext || draw::active_font() == &host_.overlay_font_bold) draw::set_active_font(nullptr);
    backdrop_.stop();
    render::menu_layers().stop = nullptr;
}

MenuPainter FrontEnd::menu_painter() {
    const auto page = [this](std::uint32_t w, std::uint32_t h) { return shell_page_now(w, h); };
    const auto paint = [this](std::uint32_t w, std::uint32_t h, const shell::Rect* window, std::vector<std::uint8_t>& out, std::vector<shell::Control>* controls) {
        return run_shell_page(shell::Pass::Paint, w, h, window, nullptr, &out, 0.0f, controls, nullptr);
    };
    const auto signature = [this] { return ui_signature(render::menu_layers().w, render::menu_layers().h, false); };
    return MenuPainter{store_, cat_, host_.ui, host_.ui_pager, fx_, retail_, router_.top(), glue_clock_ms_, host_.ui_act_ms, page, paint, signature};
}

bool FrontEnd::paint_layers(std::uint32_t view_w, std::uint32_t view_h) {
    render::MenuLayers& l = render::menu_layers();
    const ScreenId top = router_.top();
    const bool menu = l.supported && !render::menu_gpu_layers_old() && backdrop_.renderer && view_w && view_h && !settings_over_match() && !result_over_match() &&
                      top != ScreenId::Loading && top != ScreenId::InGame && top != ScreenId::PauseMenu && top != ScreenId::ReplayControls &&
                      !shell::GlueSkin::switched_off() && !RetailGlue::switched_off() && !GlueBackdrop::switched_off() &&
                      omc::platform::display_control().trial_left_ms(omc::platform::display_clock_ms()) <= 0;
    if (!menu) {
        backdrop_.leave();
        return false;
    }
    if (!l.stop) l.stop = [this] { backdrop_.stop(); };
    ensure_overlay_font();
    host_.ui_pager.enter(int(top) * 2 + int(lobby_.custom_lobby_open));
    return backdrop_.paint(view_w, view_h, menu_painter());
}

void FrontEnd::menu_ahead_frame(std::uint32_t view_w, std::uint32_t view_h) {
    if (!backdrop_.warm_due(store_, retail_.get(), glue_clock_ms_)) return;
    const shell::ShellPage page = shell_page_now(view_w, view_h);
    retail_->warm(page.zoomed() ? page.w : view_w, page.zoomed() ? page.h : view_h);
    ask_campaign_flows(false);
    ask_achievements(false);
    player_files(true);
}

bool FrontEnd::ask_campaign_flows(bool wanted) {
    if (campaign_.camp_flows_read || !backdrop_.ahead || (wanted && !backdrop_.ahead->on)) return false;
    backdrop_.ahead->ask("campaigns", [this, &store = store_](RetailGlue&) -> MenuAhead::Adopt {
        auto got = std::make_shared<std::vector<campaign::CampaignFlow>>();
        try {
            *got = campaign::load_campaign_flow(store);
        } catch (const std::exception&) {
            got->clear();
        }
        return [this, got] { campaign_.adopt_flows(std::move(*got)); };
    }, wanted);
    return true;
}

bool FrontEnd::ask_achievements(bool wanted) {
    if (ach_loaded_ || !backdrop_.ahead || (wanted && !backdrop_.ahead->on)) return false;
    backdrop_.ahead->ask("achievements", [this, &store = store_](RetailGlue&) -> MenuAhead::Adopt {
        auto got = std::make_shared<AchievementCatalog>();
        try {
            got->load(store);
        } catch (const std::exception&) {
        }
        return [this, got] {
            if (ach_loaded_) return;
            ach_loaded_ = true;
            ach_catalog_ = std::move(*got);
        };
    }, wanted);
    return true;
}

bool FrontEnd::ask_map_starts(int index) {
    if (index < 0 || index >= int(setup_.maps.size()) || !backdrop_.ahead || !backdrop_.ahead->on) return false;
    const platform::MapEntry e = setup_.maps[std::size_t(index)];
    if (e.path.empty() || setup_.map_starts_cache.count(e.path)) return false;
    backdrop_.ahead->ask("starts|" + e.path, [this, e, &store = store_](RetailGlue&) -> MenuAhead::Adopt {
        const int n = MapSetup::read_starts(store, e);
        return [this, e, n] { setup_.map_starts_cache[e.path] = n; };
    });
    return true;
}

}

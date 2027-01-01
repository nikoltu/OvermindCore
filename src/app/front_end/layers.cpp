
#include "omc/app/front_end.hpp"
#include "omc/app/menu_ahead.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/player_files.hpp"
#include "omc/app/shell_glue_skin.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app {

FrontEnd::~FrontEnd() {
    load_.worker.settle();
    recordings_.writer.wait();
    keep_quit_victory();
    story_leave();
    setup_.ahead = portraits_.ahead = nullptr;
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
        backdrop_.shown.reset();
        backdrop_.drop_coming();
        backdrop_.leave();
        return false;
    }
    if (!l.stop) l.stop = [this] { backdrop_.stop(); };
    ensure_overlay_font();
    backdrop_.next_path.clear();
    const auto same = [](const ScreenRouter& a, const ScreenRouter& b) {
        if (a.depth() != b.depth()) return false;
        for (std::size_t i = 0; i < a.depth(); ++i)
            if (a.at(i) != b.at(i)) return false;
        return true;
    };
    const auto page_key = [this] { return int(router_.top()) * 2 + int(lobby_.custom_lobby_open); };
    std::optional<ScreenRouter>& shown = backdrop_.shown;
    std::optional<MenuBackdrop::Coming>& coming = backdrop_.coming;
    const bool sized = l.on && l.w == view_w && l.h == view_h;
    if (shown && !same(router_, *shown) && !(coming && same(router_, coming->router))) {
        backdrop_.drop_coming();
        if (sized && !window_whole_old() && !skirmish_ && !lobby_.net_match && !backdrop_.held && backdrop_.ahead_open(glue_clock_ms_) &&
            MenuBackdrop::turns(shown->top(), router_.top()))
            coming = MenuBackdrop::Coming{router_, glue_clock_ms_, lobby_.custom_lobby_open};
    }
    if (coming) {
        const bool late = glue_clock_ms_ - coming->since_ms > MenuBackdrop::kLongestHoldMs;
        const bool lobby_open = lobby_.custom_lobby_open, page_open = campaign_.page_open;
        const shell::UiState ui = host_.ui;
        const shell::ShellPager pager = host_.ui_pager;
        router_ = coming->router;
        lobby_.custom_lobby_open = coming->lobby_open;
        host_.ui_pager.enter(page_key());
        const bool open = !sized || late || backdrop_.ready(menu_painter());
        host_.ui = ui;
        host_.ui_pager = pager;
        campaign_.page_open = page_open;
        if (open) {
            lobby_.custom_lobby_open = coming->lobby_open;
            if (late) {
                backdrop_.held = true;
                backdrop_.held_ms = coming->since_ms;
            }
            backdrop_.drop_coming();
        } else {
            router_ = *shown;
            lobby_.custom_lobby_open = lobby_open;
        }
    }
    host_.ui_pager.enter(page_key());
    const bool drawn = backdrop_.paint(view_w, view_h, menu_painter());
    if (drawn && !backdrop_.held && !backdrop_.turning) shown = router_;
    return drawn;
}

void FrontEnd::menu_ahead_frame(std::uint32_t view_w, std::uint32_t view_h) {
    const bool due = backdrop_.warm_due(store_, retail_.get(), glue_clock_ms_);
    setup_.ahead = portraits_.ahead = backdrop_.ahead.get();
    const bool room = !window_whole_old() && campaign_.story_match && skirmish_ && router_.top() == ScreenId::InGame && view_w && view_h;
    if (!room) {
        backdrop_.room_warmed = false;
    } else if (!backdrop_.room_warmed && backdrop_.open_ahead(store_, retail_.get())) {
        backdrop_.room_warmed = true;
        backdrop_.ahead->forget_next();
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        retail_->warm(view_w, view_h, ahead_room_scenes());
        backdrop_.room_seen = 0;
    }
    if (room && backdrop_.room_warmed) foresee_windows();
    if (!due) return;
    const shell::ShellPage page = shell_page_now(view_w, view_h);
    const std::uint32_t page_w = page.zoomed() ? page.w : view_w, page_h = page.zoomed() ? page.h : view_h;
    if (window_whole_old()) {
        retail_->warm(page_w, page_h);
    } else {
        for (const ScreenId id : MenuBackdrop::targets(router_.top(), backdrop_.layer_controls)) {
            retail_->warm(page_w, page_h, ahead_scenes_of(id));
            if (id == ScreenId::Challenges) ask_challenges(backdrop_.ahead.get(), campaign_, store_, false);
        }
    }
    ask_campaign_flows(false);
    ask_achievements(false);
    if (!window_whole_old()) {
        setup_.ask_first(store_);
        if (!coll_loaded_)
            backdrop_.ahead->ask("collection", [this, &store = store_](RetailGlue&) -> MenuAhead::Adopt {
                auto got = std::make_shared<CollectionCatalog>();
                try {
                    got->load(store);
                } catch (const std::exception&) {
                }
                return [this, got] {
                    if (coll_loaded_) return;
                    coll_loaded_ = true;
                    coll_catalog_ = std::move(*got);
                };
            }, false);
    }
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

bool ask_challenges(MenuAhead* ahead, CampaignFlow& flow, casc::Storage& store, bool wanted) {
    if (window_whole_old() || flow.challenges_read || !ahead || (wanted && !ahead->on)) return false;
    ahead->ask("challenges", [&flow, &store](RetailGlue&) -> MenuAhead::Adopt {
        auto got = std::make_shared<CampaignFlow>();
        got->read_challenges(store);
        return [&flow, got] {
            if (flow.challenges_read) return;
            flow.challenges_read = true;
            flow.challenges = std::move(got->challenges);
        };
    }, wanted);
    return true;
}

}

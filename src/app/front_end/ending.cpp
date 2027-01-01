#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>

#include "omc/app/credits_roll.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/scene_film.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/campaign/unit_films.hpp"

namespace omc::app {

struct EndingView {
    EndingView(video::DialogFilms::Load load, video::FilmSound::Access access) : film(std::move(load), std::move(access)) {}

    SceneFilm film;
    CreditsView credits;
    bool rolling = false;
    bool told = false;
    bool pressed = false;
    std::optional<std::chrono::steady_clock::time_point> window_left;
    std::int64_t left_tick = 0;

    bool between(const campaign::MissionScript& script) const {
        return window_left && !script.credits_shown() && (script.ending_film_shown() || script.runtime().vm().now() <= left_tick) &&
               std::chrono::steady_clock::now() - *window_left < ModelHold::kMost;
    }
};

void FrontEnd::ending_prepare() {
    if (campaign::native_switch("OMC_CAMPAIGN_ENDING_OLD")) return;
    scene_films_prepare();
    campaign_.ending = campaign_.scene_films;
}

void FrontEnd::scene_films_prepare() {
    campaign_.scene_films.reset();
    if (!skirmish_) return;
    const auto load = [this](const std::string& path) {
        const std::string file = video::film_path(path);
        for (const char* root : {"campaigns/liberty.sc2campaign/base.sc2assets/", "campaigns/liberty.sc2campaign/enus.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/",
                                 "mods/liberty.sc2mod/enus.sc2assets/", "mods/core.sc2mod/base.sc2assets/", "mods/core.sc2mod/enus.sc2assets/"}) {
            try {
                if (std::vector<std::uint8_t> bytes = store_.read_by_name(root + file); !bytes.empty()) return bytes;
            } catch (const std::exception&) {
            }
        }
        return std::vector<std::uint8_t>{};
    };
    const auto access = [this](const video::FilmSound::Use& use) {
        if (skirmish_ && skirmish_->audio()) skirmish_->audio()->with_mixer(use);
    };
    const auto view = std::make_shared<EndingView>(load, access);
    campaign_.scene_films = view;
    const std::weak_ptr<EndingView> weak = view;
    skirmish_->mission_hooks().film_seconds = [weak](const std::string& path) {
        const std::shared_ptr<EndingView> live = weak.lock();
        return live ? live->film.length(path) : 0.0;
    };
    if (campaign_.mission_match) campaign_.mission_match->script().set_film_length(skirmish_->mission_hooks().film_seconds);
}

bool FrontEnd::ending_begin() {
    if (!campaign_.ending) return false;
    if (!campaign_.mission_match || !skirmish_ || !campaign_.mission_match->script().ending_open() || !router_.edge_for("Return to Game")) {
        if (campaign_.mission_match && campaign_.mission_match->script().ending_open()) {
            campaign::MissionScript& script = campaign_.mission_match->script();
            script.close_ending();
            keep_transition(script);
        }
        campaign_.ending.reset();
        return false;
    }
    host_.result_kept = false;
    campaign_.mission_match->play_on();
    if (!campaign::native_switch("OMC_WINDOW_FILM_GAP_OLD")) {
        campaign_.ending->window_left = std::chrono::steady_clock::now();
        campaign_.ending->left_tick = campaign_.mission_match->script().runtime().vm().now() + 1;
    }
    return router_.follow("Return to Game");
}

void FrontEnd::ending_input(render::InputState& in, float dt_ms) {
    if (campaign_.scene_films && skirmish_) campaign_.scene_films->film.playing = !skirmish_->pause_menu_open() && !skirmish_->paused();
    if (!campaign_.ending || !campaign_.mission_match || !skirmish_) return;
    EndingView& view = *campaign_.ending;
    campaign::MissionScript& script = campaign_.mission_match->script();
    const bool halted = skirmish_->pause_menu_open() || skirmish_->paused();
    view.film.playing = !halted;
    if (halted) return;
    const bool heard = menu_under_old() || open_layers().hears(ScreenLayer::Film);
    if (!script.credits_shown()) {
        view.rolling = false;
        if (heard && in.quit && script.skip_ending_film()) {
            in.quit = false;
            overlay_quit_held_ = true;
        }
        return;
    }
    if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
    const RetailGlue::SkinScope skin(*retail_, "Terr");
    if (!view.rolling) {
        view.rolling = view.pressed = true;
        view.told = false;
        view.credits.open(*retail_);
    }
    if (!heard) return view.credits.roll().advance(dt_ms);
    const bool click = in.left_pressed && !view.pressed;
    view.pressed = in.left_pressed;
    if (click && in.view_w && in.view_h) view.credits.press(*retail_, in.view_w, in.view_h, in.mouse_x, in.mouse_y);
    in.left_pressed = in.left_down = false;
    view.credits.roll().advance(dt_ms);
    if (!view.told && (in.quit || view.credits.roll().finished())) {
        view.told = true;
        script.raise_credits_finished(1);
    } else if (in.quit && !campaign::native_switch("OMC_CREDITS_ESCAPE_OLD")) {
        script.close_ending();
        campaign_.end_choice = EndGameChoice::Abort;
    }
    if (in.quit) {
        in.quit = false;
        overlay_quit_held_ = true;
    }
}

void FrontEnd::ending_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.scene_films || !campaign_.mission_match || !skirmish_ || (skirmish_->pause_menu_open() && menu_under_old()) || !view_w || !view_h) return;
    EndingView& view = *campaign_.scene_films;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    if (view.rolling && script.credits_shown() && retail_) {
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        view.credits.paint(*retail_, out, view_w, view_h);
        view.film.rest();
    } else if (!view.film.paint(script, skirmish_->mission_hooks().room_now(), out, view_w, view_h)) {
        if (!view.between(script)) return view.window_left.reset();
        out.assign(std::size_t(view_w) * view_h * 4, 0);
        for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;
        return;
    }
    view.window_left.reset();
    const campaign::MissionScript::Presentation& p = script.presentation();
    const auto ink = [](double part) { return std::uint8_t(std::lround(std::clamp(part, 0.0, 1.0) * 255.0)); };
    if (const double fade = p.fade(campaign::native_switch("OMC_SCENE_RAMP_OLD") ? double(script.runtime().vm().now()) : skirmish_->mission_hooks().room_now()); fade > 0.0)
        draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), ink(p.fade_r), ink(p.fade_g), ink(p.fade_b), ink(fade));
}

void FrontEnd::ending_finish() {
    const campaign::MissionScript& script = campaign_.mission_match->script();
    keep_transition(script);
    if (router_.top() == ScreenId::PauseMenu) router_.follow("Resume");
    const std::string path = story_next_path();
    release_match();
    if (!path.empty() && is_story_map(store_, path)) {
        campaign::forget_room_banks(campaign_bank_dir());
        if (story_go(path, "story map leads on")) return;
    }
    leave_mission();
    if (campaign_.camp_done.count(campaign_.camp_pick)) campaign_.camp_pick.clear();
    router_.follow("story map closed");
}

}

#include <chrono>
#include <cstdlib>
#include <map>
#include <memory>

#include "omc/app/dialog_templates.hpp"
#include "omc/app/dialog_view.hpp"
#include "omc/app/film_caption.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/window_film.hpp"
#include "omc/campaign/dialog_films.hpp"
#include "omc/campaign/unit_films.hpp"

namespace omc::app {

namespace {

constexpr char kTopBand[] = "top:";

DialogLook story_look() {
    using campaign::DialogImageShape;
    DialogLook look;
    look.dialog = {"@@UI/TriggerDialogFrameBackground", DialogImageShape::Border, true};
    const std::string band = std::getenv("OMC_DIALOG_BUTTON_OLD") ? kTopBand : "upper:";
    look.button = {band + "@@UI/StandardGlueButtonNormal", DialogImageShape::Border, false};
    look.button_hover = {band + "@@UI/StandardGlueButtonHover", DialogImageShape::Border, false};
    look.title_style = "TriggerDialogFrameTitle";
    look.text_style = "TriggerControlLabel";
    look.tooltip_style = "StandardTooltip";
    look.button_style = "GlueButton";
    return look;
}

}

struct StoryDialogs {
    std::unique_ptr<video::FilmSound> sound;
    std::unique_ptr<video::DialogFilms> films;
    std::unique_ptr<DialogTemplates> templates;
    std::unique_ptr<GlueBackdrop> scenes;
    std::unique_ptr<DialogView> view;
    std::map<std::string, std::vector<std::uint8_t>> bands;

    ui::PaintImage top_band(RetailGlue& art, const std::string& ref) {
        const ui::PaintImage sheet = art.image(ref);
        if (!sheet.ok() || sheet.h <= sheet.w) return sheet;
        std::vector<std::uint8_t>& own = bands[ref];
        own.assign(sheet.rgba->begin(), sheet.rgba->begin() + std::ptrdiff_t(std::size_t(sheet.w) * sheet.w * 4));
        return {sheet.w, sheet.w, &own};
    }
    std::weak_ptr<MissionMatch> match;
    std::int64_t tick = 0;
    void follow(const std::shared_ptr<MissionMatch>& now) {
        const std::int64_t at = now->script().runtime().vm().now();
        if ((match.lock() != now || at < tick) && !campaign::native_switch("OMC_DIALOG_FORGET_OLD")) view->forget();
        match = now;
        tick = at;
    }
    bool was_down = false;
    bool touch_held = false;
    void hold(MeleeGame& game, bool on) {
        if (!(on || touch_held) || campaign::native_switch("OMC_TOUCH_WINDOWS_OLD")) return;
        touch_held = on;
        game.hold_touch(on);
    }
};

void FrontEnd::touch_guard(render::InputState& in) {
    if (!campaign_.mission_match || touch_guard_old()) {
        touch_shut_ = false;
        return;
    }
    const bool menu = skirmish_->pause_menu_open() && !campaign::native_switch("OMC_TOUCH_GUARD_MENU_OLD");
    const std::int32_t item = skirmish_->mission_hooks().touch.act_item;
    const bool same = item && campaign_.story_dialogs && campaign_.story_dialogs->view && campaign_.story_dialogs->view->hovered() == item;
    if (in.left_pressed && !menu && skirmish_->mission_hooks().touch.acted() && !same) touch_shut_ = true;
    if (!touch_shut_) return;
    touch_shut_ = in.left_down;
    in.left_down = in.left_pressed = in.left_released = false;
}

void FrontEnd::story_dialog_input(render::InputState& in) {
    if (!campaign_.mission_match || !skirmish_ || !retail_ || router_.top() != ScreenId::InGame) return;
    MissionHooks& hooks = skirmish_->mission_hooks();
    hooks.subtitle_box.reset();
    hooks.dialogs_open = false;
    hooks.subtitle_hidden = subtitle_seat(campaign_.mission_match->script(), false) == SubtitleSeat::Hidden;
    hooks.dialog_boxes.clear();
    const campaign::DialogSystem& dialogs = campaign_.mission_match->script().dialogs();
    if (dialogs.dialogs().empty()) {
        if (campaign_.story_dialogs) campaign_.story_dialogs->hold(*skirmish_, false);
        return;
    }
    if (!campaign_.story_dialogs) campaign_.story_dialogs = std::make_shared<StoryDialogs>();
    StoryDialogs& s = *campaign_.story_dialogs;
    if (!s.view) {
        DialogHost host;
        const bool plain = campaign::native_switch("OMC_DIALOG_LOOK_OLD");
        host.image = [this, plain, &s](const std::string& ref) {
            if (!retail_) return ui::PaintImage{};
            if (!plain && ref.rfind(kTopBand, 0) == 0) return s.top_band(*retail_, ref.substr(sizeof(kTopBand) - 1));
            return retail_->image(ref);
        };
        host.font = [this, plain](const std::string& name) -> const render::OverlayFont* {
            if (!retail_) return nullptr;
            if (plain) return retail_->font(retail_->style(name));
            ui::FontStyle face;
            face.font = name;
            return retail_->font(face);
        };
        host.styles = retail_->styles();
        host.cover = [] { return omc::platform::screen_cover(); };
        s.templates = std::make_unique<DialogTemplates>([this] { return retail_.get(); });
        s.templates->picture = [this](const PortraitShot& shot) { return story_model_picture(shot); };
        s.templates->scene = [this, &s](const std::string& file, std::uint32_t w, std::uint32_t h, double ms) {
            if (!backdrop_.renderer) return ui::PaintImage{};
            if (!s.scenes) {
                s.scenes = std::make_unique<GlueBackdrop>(store_, models_, backdrop_.renderer);
                s.scenes->set_scene_renderer(backdrop_.scene_renderer);
            }
            const GlueBackdrop::Frame* f = s.scenes->frame(file, w, h, ms);
            return f && !f->rgba.empty() ? ui::PaintImage{f->w, f->h, &f->rgba} : ui::PaintImage{};
        };
        s.templates->sound = [this](const std::string& name) { host_.ui.sounds.push_back(name); };
        host.templates = s.templates.get();
        host.send = [this, &s](const campaign::DialogInput& out) {
            const bool click = out.type == campaign::DialogEventType::Clicked, check = out.type == campaign::DialogEventType::Checked;
            if (click || check) {
                const std::string own = s.templates && campaign_.mission_match ? s.templates->click_sound(campaign_.mission_match->script().dialogs(), out.item) : std::string();
                host_.ui.sounds.push_back(!own.empty() ? own : click ? shell::kSoundButton : shell::kSoundCheck);
            }
            if (skirmish_)
                skirmish_->mission_input({MissionInputKind::DialogControl, std::uint32_t(out.item), out.value, campaign::encode_dialog_input(out)});
        };
        if (!video::DialogFilms::old()) {
            s.sound = std::make_unique<video::FilmSound>([this](const video::FilmSound::Use& use) {
                if (skirmish_ && skirmish_->audio()) skirmish_->audio()->with_mixer(use);
            }, "Movie");
            s.films = std::make_unique<video::DialogFilms>([this](const std::string& path) { return read_film(store_, video::film_path(path)); }, s.sound.get());
            host.film = [&s](std::int32_t item, const campaign::DialogFilm& film, double seconds) { return s.films->image(item, film, seconds); };
        }
        s.view = std::make_unique<DialogView>(1, std::move(host), plain ? DialogLook{} : story_look());
    }
    s.follow(campaign_.mission_match);
    s.view->set_growing(campaign_.mission_match->script().question_dialog());
    s.view->update(dialogs, in.view_w, in.view_h);
    const std::int32_t under = campaign_.mission_match->script().subtitle_dialog();
    std::optional<HudRect> box;
    if (const campaign::Dialog* d = under ? dialogs.dialog(under) : nullptr; d) {
        const ui::Rect r = s.view->dialog_rect(under);
        if (r.w > 0.0f && r.h > 0.0f) box = HudRect{int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h)};
    }
    hooks.subtitle_box = box;
    hooks.dialogs_open = true;
    for (const ui::Rect& r : s.view->taken(dialogs))
        hooks.dialog_boxes.push_back({int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h)});
    DialogPointer p;
    p.x = in.mouse_x;
    p.y = in.mouse_y;
    p.down = in.left_down;
    p.wheel = int(in.wheel);
    const bool on_bar = hooks.bar_on_top && skirmish_->hud_buttons().at(in.mouse_x, in.mouse_y);
    const bool under_menu = !menu_under_old() && !open_layers().hears(ScreenLayer::Question);
    if (on_bar || under_menu) p.x = p.y = -1.0f, p.down = false;
    p.now_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    s.view->pointer(dialogs, p);
    const bool question = question_over_panel();
    if (question && !under_menu) in.right_down = in.right_pressed = in.right_released = false;
    const bool covered = !under_menu && (question || (!on_bar && s.view->covers(in.mouse_x, in.mouse_y)));
    s.hold(*skirmish_, covered);
    if (covered) {
        in.left_down = in.left_pressed = in.left_released = false;
        in.wheel = 0.0f;
    }
}

void FrontEnd::story_dialog_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.mission_match || !campaign_.story_dialogs || !campaign_.story_dialogs->view || !view_w || !view_h) return;
    const campaign::MissionScript& ms = campaign_.mission_match->script();
    if (ms.dialogs().dialogs().empty()) return story_dialog_films_free();
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (out.size() != bytes) out.assign(bytes, 0);
    if (question_over_panel() && !campaign::native_switch("OMC_DIALOG_LOOK_OLD"))
        draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), 0, 0, 0, 180);
    campaign_.story_dialogs->view->set_growing(ms.question_dialog());
    campaign_.story_dialogs->view->draw(ms.dialogs(), double(ms.runtime().vm().now()), out, view_w, view_h);
    const MissionHooks& hooks = skirmish_->mission_hooks();
    if (hooks.subtitle_box && !hooks.subtitle_hidden && retail_ && !campaign::native_switch("OMC_WINDOW_SUBTITLE_OLD") &&
        (skirmish_->story_view() || !campaign::console_shown(ms, ms.runtime().vm().now()))) {
        std::vector<std::pair<std::string, std::string>> lines;
        for (const MissionCaption& c : campaign_.mission_match->text().captions) lines.emplace_back(c.speaker, c.text);
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        subtitle_box(*retail_, lines, subtitle_spot(*hooks.subtitle_box, view_h), out, view_w, view_h);
    }
    story_dialog_films_free();
}

void FrontEnd::story_dialog_films_free() {
    if (campaign_.story_dialogs && campaign_.story_dialogs->films) campaign_.story_dialogs->films->end_frame();
}

}

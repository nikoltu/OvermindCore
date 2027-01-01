#include "omc/platform/disk_room.hpp"
#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/mercenary_window.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/report_window.hpp"
#include "omc/app/research_window.hpp"
#include "omc/app/shell_mission_archive.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/store_window.hpp"
#include "omc/app/story_panels_view.hpp"
#include "omc/app/touch_reach.hpp"
#include "omc/app/window_fit.hpp"
#include "omc/app/campaign_shelf.hpp"
#include "omc/campaign/bank_files.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/render/cutscene_render.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/render/quality.hpp"

namespace omc::app {

namespace {

bool story_client_old() {
    const char* e = std::getenv("OMC_STORY_CLIENT_OLD");
    return e && *e && *e != '0';
}

std::string folded(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool first_entry_old() {
    const char* e = std::getenv("OMC_STORY_FIRST_ENTRY_OLD");
    return e && *e && *e != '0';
}

bool story_pictures_old() {
    const char* e = std::getenv("OMC_STORY_PICTURES_OLD");
    return e && *e && *e != '0';
}

bool planet_screen_old() {
    const char* e = std::getenv("OMC_STORY_PLANETS_OLD");
    return e && *e && *e != '0';
}

template <class Act>
bool kept_inside(const Act&) {
    return false;
}

bool kept_inside(const ResearchWindowAct& act) { return act.kind == ResearchWindowAct::Kind::Question; }

}

struct PlanetScreen {
    struct Picture {
        std::vector<std::uint8_t> rgba;
        std::uint32_t w = 0, h = 0;
        double at_ms = -1.0e9;
    };
    PlanetWindow window;
    bool window_open = false;
    bool covers = false;
    StoreWindow store;
    bool store_open = false;
    ReportWindow report;
    bool report_open = false;
    ResearchWindow research;
    bool research_open = false;
    MercenaryWindow troops;
    bool troops_open = false;
    bool launched = false;
    bool talk_escape = false;
    std::map<std::string, Picture> pictures;

    StoryPanelsView view;
    campaign::StoryPanels model;
    std::map<std::int32_t, int> planet_of;
    std::size_t signature = 0;
    std::int32_t tick = 0;
    double clock_ms = 0.0;
    bool open = false;
    std::vector<std::uint8_t> rgba;
    double held_ms = -1.0;
    std::uint32_t seen_w = 0, seen_h = 0;

    template <class Run>
    bool whole(MenuAhead* ahead, MenuAhead::Channel channel, std::uint32_t w, std::uint32_t h, const Run& run) {
        const bool sized = !seen_w || (seen_w == w && seen_h == h);
        const bool late = held_ms >= 0.0 && clock_ms - held_ms > MenuBackdrop::kLongestHoldMs;
        const MenuAhead::Pass pass(window_whole_old() ? nullptr : ahead, sized && !late, channel);
        bool there = true;
        try {
            run();
        } catch (const MenuPending&) {
            there = false;
        }
        if (!pass.held()) held_ms = -1.0;
        else if (held_ms < 0.0) held_ms = clock_ms;
        if (channel == MenuAhead::kPaint && pass.held()) ++render::menu_layers().holds;
        if (channel == MenuAhead::kPaint && there) {
            seen_w = w;
            seen_h = h;
        }
        return there;
    }

    void gone() {
        held_ms = -1.0;
        seen_w = seen_h = 0;
    }

    void close_windows() {
        if (!window_open) gone();
        if (store_open) store.close();
        if (report_open) report.close();
        if (research_open) research.close();
        if (troops_open) troops.close();
        store_open = report_open = research_open = troops_open = false;
    }

    struct Told {
        bool heard = false, sends = false;
        std::int32_t entry = 0;
        campaign::StoryAction does = campaign::StoryAction::Select;
    };

    template <class Window>
    Told run(Window& window, RetailGlue& glue, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
        const auto act = window.step(glue, model, w, h, in);
        using Kind = decltype(act.kind);
        const bool heard = act.kind != Kind::None;
        return {heard, heard && !kept_inside(act), act.entry,
                act.kind == Kind::Buy ? campaign::StoryAction::Buy : act.kind == Kind::Close ? campaign::StoryAction::Close : campaign::StoryAction::Select};
    }

    Told run_open(RetailGlue& glue, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
        return store_open ? run(store, glue, w, h, in) : troops_open ? run(troops, glue, w, h, in) : run(research, glue, w, h, in);
    }

    void mirror(const campaign::MissionScript& script, campaign::StoryPanel panel) {
        const std::int64_t balance = script.conversation_value("Credits");
        const std::size_t now = (std::size_t(script.story_panels().revision()) * 131 + std::size_t(balance)) * 8 + std::size_t(panel) + 1;
        if (now == signature) return;
        signature = now;
        model = script.story_panels();
        planet_of.clear();
        for (int k = 0; k < int(campaign::StoryKind::Count); ++k)
            for (const std::int32_t id : all_of(campaign::StoryKind(k)))
                for (int t = 0; t < int(campaign::StoryText::Count); ++t) {
                    const campaign::StoryText field = campaign::StoryText(t);
                    const std::string raw = model.find(id)->text(field);
                    const bool unseen = field == campaign::StoryText::Film && campaign::StoryKind(k) != campaign::StoryKind::Report && !story_pictures_old() &&
                                        !(panel == campaign::StoryPanel::Store && !StoreWindow::old()) && !(panel == campaign::StoryPanel::Research && !ResearchWindow::old()) && !(panel == campaign::StoryPanel::Troops && !MercenaryWindow::old());
                    const bool lines = (field == campaign::StoryText::Text || panel == campaign::StoryPanel::Report) && (panel == campaign::StoryPanel::Store ? !StoreWindow::old() : panel == campaign::StoryPanel::Report && !ReportWindow::old());
                    const bool marked = panel == campaign::StoryPanel::Research && !ResearchWindow::old() && (field == campaign::StoryText::Text || field == campaign::StoryText::ContactText);
                    const bool told = panel == campaign::StoryPanel::Troops && !MercenaryWindow::old() &&
                                      (field == campaign::StoryText::Text || field == campaign::StoryText::Tech || field == campaign::StoryText::Place || field == campaign::StoryText::TechText);
                    const bool tip = field == campaign::StoryText::Tip && (panel == campaign::StoryPanel::Store ? !StoreWindow::old() : panel == campaign::StoryPanel::Research && !ResearchWindow::old());
                    if (!raw.empty() && !lines && !marked && !told && !tip) model.set_text(id, field, unseen ? std::string() : strip_text_markup(raw));
                }
        model.set_balance(0, balance);
        model.set_panel_visible(panel, 1u, true);
        if (!model.selected(0, panel) && (panel == campaign::StoryPanel::Report || first_entry_old())) {
            const campaign::StoryKind kind = panel == campaign::StoryPanel::Store    ? campaign::StoryKind::Item
                                             : panel == campaign::StoryPanel::Troops ? campaign::StoryKind::Troop
                                             : panel == campaign::StoryPanel::Report ? campaign::StoryKind::Report
                                                                                     : campaign::StoryKind::Option;
            for (const std::int32_t id : all_of(kind))
                if (model.select(0, panel, id)) break;
        }
    }

    std::vector<std::int32_t> all_of(campaign::StoryKind kind) const {
        using campaign::StoryKind;
        const StoryKind above = kind == StoryKind::Item                                  ? StoryKind::Category
                                : kind == StoryKind::Level                               ? StoryKind::Track
                                : kind == StoryKind::Option                              ? StoryKind::Level
                                                                                         : StoryKind::Count;
        if (above == StoryKind::Count) return model.entries(kind);
        std::vector<std::int32_t> out;
        for (const std::int32_t parent : all_of(above))
            for (const std::int32_t id : model.entries(kind, parent)) out.push_back(id);
        return out;
    }

    void fill(const campaign::MissionScript::PlanetPanel& panel) {
        model = campaign::StoryPanels{};
        planet_of.clear();
        std::int32_t first = 0;
        for (const campaign::MissionScript::Planet& p : panel.planets) {
            const auto text = [&](const char* key) {
                const auto it = p.text.find(key);
                return it == p.text.end() ? std::string() : strip_text_markup(it->second);
            };
            const auto either = [&](const char* a, const char* b) { return text(a).empty() ? text(b) : text(a); };
            const std::int32_t id = model.create(campaign::StoryKind::Mission);
            planet_of[id] = p.id;
            if (!first) first = id;
            model.set_text(id, campaign::StoryText::Name, either("MissionName", "MissionTitle"));
            model.set_text(id, campaign::StoryText::Place, text("PlanetName"));
            model.set_text(id, campaign::StoryText::Text, either("DescriptionText", "PlanetText"));
            model.set_text(id, campaign::StoryText::Contact, text("ContactName"));
            model.set_text(id, campaign::StoryText::ContactText, text("ContactTitle"));
            model.set_text(id, campaign::StoryText::Tech, text("TechnologyName"));
            model.set_text(id, campaign::StoryText::TechText, text("TechnologyText"));
            for (const char* key : {"PrimaryObjectiveText", "SecondaryObjectiveText"})
                if (!text(key).empty()) model.add_line(id, campaign::StoryList::Objectives, {text(key), {}, 0, false, false});
            for (const char* key : {"RewardText", "ResearchText", "BonusText"})
                if (!text(key).empty()) model.add_line(id, campaign::StoryList::Rewards, {text(key), {}, 0, false, false});
            model.set_number(id, campaign::StoryNumber::Unlocked, 1);
            model.set_number(id, campaign::StoryNumber::State, std::int32_t(campaign::StoryMissionState::Open));
            model.set_visible(id, 1u, true);
        }
        model.set_panel_visible(campaign::StoryPanel::Missions, 1u, true);
        if (first) model.select(0, campaign::StoryPanel::Missions, first);
    }
};

bool FrontEnd::question_over_panel() const {
    const char* old = std::getenv("OMC_PANEL_QUESTION_OLD");
    if ((old && *old && *old != '0') || !campaign_.mission_match || !campaign_.planets) return false;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    if (!script.planet_panel_shown() && script.story_panel_shown() == campaign::StoryPanel::Count) return false;
    return script.question_open() && (campaign_.planets->open || campaign_.planets->window_open);
}

static bool window_sounds_old() {
    static const bool old = std::getenv("OMC_WINDOW_SOUNDS_OLD") != nullptr;
    return old;
}

static const char* window_sound(campaign::StoryPanel panel, campaign::StoryAction does) {
    const bool picks = does == campaign::StoryAction::Select;
    if (window_sounds_old() || (!picks && does != campaign::StoryAction::Buy)) return install_ids::kSoundButton;
    if (panel == campaign::StoryPanel::Troops) return picks ? install_ids::kSoundTroopPick : install_ids::kSoundTroopHire;
    return panel == campaign::StoryPanel::Research && picks ? install_ids::kSoundResearchPick : install_ids::kSoundButton;
}

static PlanetWindowInput window_input(const render::InputState& in) {
    PlanetWindowInput v;
    v.x = in.mouse_x;
    v.y = in.mouse_y;
    v.down = in.left_down;
    v.wheel = in.wheel;
    v.escape = in.quit;
    v.keys = in.key_tokens;
    v.enter = std::find(in.key_tokens.begin(), in.key_tokens.end(), "Enter") != in.key_tokens.end();
    return v;
}

void FrontEnd::close_star_window() {
    campaign_.planets->window_open = false;
    campaign_.planets->window.close();
    campaign_.planets->gone();
    campaign_.planets->pictures.clear();
}

static void keep_window_keys(render::InputState& in) {
    if (window_keys_old()) return;
    const auto menu = [](const std::string& t) { return t.size() > 1 && t[0] == 'F' && std::isdigit(static_cast<unsigned char>(t[1])); };
    in.key_tokens.erase(std::remove_if(in.key_tokens.begin(), in.key_tokens.end(), [&](const std::string& t) { return !menu(t); }), in.key_tokens.end());
    in.text.clear();
    in.key_char = 0;
    in.key_again.clear();
    for (bool& k : in.key_num) k = false;
}

OpenLayers FrontEnd::open_layers() const {
    OpenLayers l;
    if (!skirmish_) return l;
    const HudMenuUi& m = skirmish_->hud_ui().menu;
    l.open(ScreenLayer::Panel, m.help_open || m.social_open || m.chat_panel_open);
    l.open(ScreenLayer::Log, m.message_log_open);
    l.open(ScreenLayer::Menu, skirmish_->pause_menu_open());
    l.open(ScreenLayer::Page, settings_over_match());
    l.open(ScreenLayer::Window, campaign_.planets && (campaign_.planets->open || campaign_.planets->window_open));
    if (!campaign_.mission_match) return l;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    l.open(ScreenLayer::Dialogs, !script.dialogs().dialogs().empty());
    l.open(ScreenLayer::Question, script.question_open());
    l.open(ScreenLayer::Film, script.credits_shown() || script.ending_film_shown());
    return l;
}

void FrontEnd::story_planet_input(render::InputState& in, float dt_ms) {
    const OpenLayers layers = open_layers();
    if (menu_under_old() || layers.hears(ScreenLayer::Question)) return story_window_input(in, dt_ms);
    if (layers.match_stands()) return;
    render::InputState still;
    still.view_w = in.view_w;
    still.view_h = in.view_h;
    still.mouse_x = still.mouse_y = -1.0f;
    story_window_input(still, dt_ms);
}

void FrontEnd::story_window_input(render::InputState& in, float dt_ms) {
    if (question_over_panel()) {
        campaign_.planets->clock_ms += double(dt_ms);
        campaign_.planets->launched = false;
        in.quit = false;
        in.key_tokens.clear();
        return;
    }
    if (campaign_.planets) campaign_.planets->open = false;
    if (campaign_.planets && campaign_.planets->window_open && (!campaign_.mission_match || !campaign_.mission_match->script().planet_panel_shown())) close_star_window();
    if (!campaign_.story_match || !campaign_.mission_match || !skirmish_ || router_.top() != ScreenId::InGame || planet_screen_old()) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::MissionScript::PlanetPanel& panel = script.planet_panel();
    const campaign::StoryPanel store = script.planet_panel_shown() ? campaign::StoryPanel::Count : script.story_panel_shown();
    const campaign::StoryPanel showing = script.planet_panel_shown() ? campaign::StoryPanel::Missions : store;
    if (showing == campaign::StoryPanel::Count) {
        if (campaign_.planets && campaign_.planets->signature) campaign_.planets->pictures.clear();
        if (campaign_.planets) campaign_.planets->signature = 0;
        if (campaign_.planets) campaign_.planets->close_windows();
        if (campaign_.planets) campaign_.planets->launched = false;
        return;
    }
    if (!campaign_.planets) {
        campaign_.planets = std::make_shared<PlanetScreen>();
        PlanetScreen* own = campaign_.planets.get();
        const auto heard = [this](const video::FilmSound::Use& use) {
            if (skirmish_ && skirmish_->audio()) skirmish_->audio()->with_mixer(use);
        };
        own->store.set_film_sound(heard);
        own->research.set_film_sound(heard);
        own->troops.set_film_sound(heard);
        if (!story_pictures_old())
            own->view.set_pictures([this, own](StoryPicture kind, const std::string& name, int w, int h, double) -> ui::PaintImage {
                if (kind == StoryPicture::Film) return {};
                if (kind == StoryPicture::Model) return planet_window_picture(*own, name, int(PlanetPicture::Planet), w, h);
                if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
                return retail_->ready() ? retail_->image(name) : ui::PaintImage{};
            });
    }
    PlanetScreen& s = *campaign_.planets;
    if (!escape_hold_old()) {
        if (escape_quiet_ms_ >= kEscapeGapMs) s.talk_escape = false;
        if (in.quit && script.talking()) {
            skirmish_->mission_input({MissionInputKind::TransmissionSkip, 0, talk_escape_old() ? 0 : 1});
            s.talk_escape = true;
            in.quit = false;
        } else if (s.talk_escape || (s.launched && !s.window.menu_open())) {
            in.quit = false;
        }
    }
    if (store == campaign::StoryPanel::Count && planet_window_input(s, panel, in, dt_ms)) return;
    if (store == campaign::StoryPanel::Count) {
        std::size_t signature = panel.planets.size();
        for (const campaign::MissionScript::Planet& p : panel.planets) {
            signature = signature * 131 + std::size_t(p.id) * 8 + std::size_t(p.state);
            for (const auto& [k, v] : p.text) signature = signature * 131 + std::hash<std::string>{}(v);
        }
        if (s.signature != signature) {
            s.signature = signature;
            s.fill(panel);
        }
    } else {
        s.mirror(script, store);
    }
    s.open = true;
    s.clock_ms += double(dt_ms);
    s.store_open = store == campaign::StoryPanel::Store && !StoreWindow::old();
    s.report_open = store == campaign::StoryPanel::Report && !ReportWindow::old();
    s.research_open = store == campaign::StoryPanel::Research && !ResearchWindow::old();
    s.troops_open = store == campaign::StoryPanel::Troops && !MercenaryWindow::old();
    if (s.store_open || s.report_open || s.research_open || s.troops_open) {
        if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
        const bool drawn = retail_->ready() && in.view_w && in.view_h;
        follow_models(*retail_);
        s.store_open = s.store_open && drawn;
        s.report_open = s.report_open && drawn;
        s.research_open = s.research_open && drawn;
        s.troops_open = s.troops_open && drawn;
    }
    const auto taken = [&in] {
        in.left_down = in.left_pressed = in.left_released = false;
        in.right_down = in.right_pressed = in.right_released = false;
        in.wheel = 0.0f;
        in.quit = false;
        in.mouse_x = float(in.view_w) * 0.5f;
        in.mouse_y = float(in.view_h) * 0.5f;
        keep_window_keys(in);
    };
    if (s.store_open || s.research_open || s.troops_open) {
        PlanetWindowInput v = window_input(in);
        v.clock_ms = s.clock_ms;
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        PlanetScreen::Told act;
        s.whole(backdrop_.ahead.get(), MenuAhead::kInput, in.view_w, in.view_h, [&] { act = s.run_open(*retail_, in.view_w, in.view_h, v); });
        if (act.heard) host_.ui.sounds.push_back(window_sound(store, act.sends ? act.does : campaign::StoryAction::Close));
        if (act.sends) skirmish_->mission_input({MissionInputKind::StoryPanel, std::uint32_t(act.entry), int(store) | int(act.does) << 4});
        taken();
        return;
    }
    if (s.report_open) {
        PlanetWindowInput v = window_input(in);
        v.clock_ms = s.clock_ms;
        s.report.set_awards([this](const std::string& id) { return report_award(id); });
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        ReportWindowAct act;
        s.whole(backdrop_.ahead.get(), MenuAhead::kInput, in.view_w, in.view_h, [&] { act = s.report.step(*retail_, s.model, in.view_w, in.view_h, v); });
        const campaign::StoryAction does = act.kind == ReportWindowAct::Kind::Play    ? campaign::StoryAction::Launch
                                           : act.kind == ReportWindowAct::Kind::Close ? campaign::StoryAction::Close
                                                                                      : campaign::StoryAction::Select;
        if (act.kind != ReportWindowAct::Kind::None) host_.ui.sounds.push_back(shell::kSoundButton);
        if (act.kind != ReportWindowAct::Kind::None)
            skirmish_->mission_input({MissionInputKind::StoryPanel, std::uint32_t(act.entry), int(store) | int(does) << 4 | act.difficulty << 8});
        taken();
        return;
    }
    s.view.resize(int(in.view_w), int(in.view_h), float(in.view_h) / 800.0f);
    StoryViewInput v;
    v.x = in.mouse_x;
    v.y = in.mouse_y;
    v.down = in.left_down;
    v.wheel = in.wheel;
    v.escape = in.quit;
    v.clock_ms = s.clock_ms;
    for (const std::string& t : in.key_tokens) {
        v.up = v.up || t == "Up";
        v.below = v.below || t == "Down";
        v.enter = v.enter || t == "Enter";
    }
    s.view.update(s.model, 0, showing, v);
    for (const campaign::StoryInput& out : s.view.take_inputs(++s.tick)) {
        if (store != campaign::StoryPanel::Count) {
            const int code = int(store) | int(out.action) << 4 | std::max(0, out.value) << 8;
            skirmish_->mission_input({MissionInputKind::StoryPanel, std::uint32_t(out.entry), code});
        } else if (out.action == campaign::StoryAction::Select) s.model.submit(out);
        else if (out.action == campaign::StoryAction::Close && panel.back_enabled)
            skirmish_->mission_input({MissionInputKind::PlanetCancel});
        else if (out.action == campaign::StoryAction::Launch && s.planet_of.count(out.entry))
            s.launched = skirmish_->mission_input({MissionInputKind::PlanetLaunch, std::uint32_t(s.planet_of.at(out.entry)), campaign_.camp_difficulty});
    }
    s.model.step(s.tick);
    taken();
}

bool FrontEnd::planet_window_input(PlanetScreen& s, const campaign::MissionScript::PlanetPanel& panel, render::InputState& in, float dt_ms) {
    if (PlanetWindow::old()) return false;
    if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
    if (!retail_->ready() || !in.view_w || !in.view_h) return false;
    if (!s.window_open) {
        s.window_open = true;
        s.window.set_difficulty(std::clamp(campaign_.camp_difficulty, 1, 4));
        skirmish_->mission_input({MissionInputKind::PlanetReady});
    }
    s.clock_ms += double(dt_ms);
    follow_models(*retail_);
    PlanetWindowInput v = window_input(in);
    v.clock_ms = s.clock_ms;
    const RetailGlue::SkinScope skin(*retail_, "Terr");
    PlanetWindowAct act;
    const bool menu_was = s.window.menu_open();
    s.whole(backdrop_.ahead.get(), MenuAhead::kInput, in.view_w, in.view_h, [&] { act = s.window.step(*retail_, panel, in.view_w, in.view_h, v); });
    const bool other_level = campaign_.camp_difficulty != s.window.difficulty();
    campaign_.camp_difficulty = s.window.difficulty();
    if (menu_was != s.window.menu_open() && act.kind == PlanetWindowAct::Kind::None && !window_sounds_old())
        host_.ui.sounds.push_back(!menu_was ? shell::kSoundMenuOpen : other_level ? shell::kSoundMenuPick : shell::kSoundMenuClose);
    if (act.kind != PlanetWindowAct::Kind::None) {
        s.launched = false;
        host_.ui.sounds.push_back(act.kind == PlanetWindowAct::Kind::Select && !window_sounds_old() ? install_ids::kSoundPlanet : install_ids::kSoundButton);
    }
    switch (act.kind) {
        case PlanetWindowAct::Kind::Select: skirmish_->mission_input({MissionInputKind::PlanetSelect, std::uint32_t(act.planet)}); break;
        case PlanetWindowAct::Kind::Contact: skirmish_->mission_input({MissionInputKind::PlanetContact}); break;
        case PlanetWindowAct::Kind::Close: skirmish_->mission_input({MissionInputKind::PlanetCancel}); break;
        case PlanetWindowAct::Kind::Launch:
            s.launched = skirmish_->mission_input({MissionInputKind::PlanetLaunch, std::uint32_t(act.planet), s.window.difficulty()});
            break;
        default: break;
    }
    in.left_down = in.left_pressed = in.left_released = false;
    in.right_down = in.right_pressed = in.right_released = false;
    in.wheel = 0.0f;
    in.quit = false;
    in.mouse_x = float(in.view_w) * 0.5f;
    in.mouse_y = float(in.view_h) * 0.5f;
    keep_window_keys(in);
    return true;
}

void FrontEnd::read_achievements() {
    if (std::exchange(ach_loaded_, true)) return;
    try {
        ach_catalog_.load(store_);
    } catch (const std::exception&) {
    }
}

void FrontEnd::touch_cover() {
    if (!campaign_.mission_match) return;
    const bool window = campaign_.planets && (campaign_.planets->open || campaign_.planets->window_open);
    skirmish_->hold_touch(!touch_guard_old() && ((window && (menu_under_old() || open_layers().hears(ScreenLayer::Question))) || campaign_.mission_match->script().credits_shown()), true);
}

ReportAward FrontEnd::report_award(const std::string& id) {
    if (!window_whole_old() && ask_achievements(true)) throw MenuPending{};
    read_achievements();
    for (const AchievementDef& d : ach_catalog_.all())
        if (d.id == id) {
            const bool earned = settings_.achievement_earned(id);
            if (shell::award_hidden(d, earned)) return {shell::kHiddenAward, shell::kHiddenAwardText, "ui_achievement", d.points, false};
            const std::string progress = shell::award_frames_old() ? std::string() : shell::award_progress(settings_, d);
            return {d.name, d.description + (progress.empty() ? "" : " (" + progress + ")"), d.icon, d.points, earned};
        }
    return {};
}

void FrontEnd::follow_models(RetailGlue& glue) {
    glue.set_model_ready([this](int kind, const std::string& link) { return planet_picture_ready(link, kind); });
}

bool FrontEnd::room_models_ready(MeleeGame& game) {
    ModelHold& hold = game.mission_hooks().hold;
    const bool late = hold.room_late();
    const auto told = [&hold](bool ready) {
        if (ready) hold.room_since.reset();
        else if (!hold.room_since) hold.room_since = std::chrono::steady_clock::now();
        return ready;
    };
    const bool whole = game.settle_story_scene(late);
    if (!game.story_view()) return told(whole);
    const std::uint32_t id = game.story_model_unit();
    const auto& units = game.world().units();
    return told((id >= units.size() || models_.camera_ready(store_, units[id].catalog_id, std::string(), game.story_model_name(), late)) && whole);
}

static MissionCaption contact_speaker(const MissionMatch& match, const std::string& link) {
    MissionCaption speaker;
    for (const MissionCaption& c : match.text().captions)
        if (c.has_portrait()) speaker = c;
    if (!speaker.has_portrait()) speaker.model = link;
    speaker.light = match.script().screen_marks().scene.planet_light;
    return speaker;
}

static void sky_glow(data::EnvLight& light) {
    if (!campaign::native_switch("OMC_PLANET_GLOW_OLD")) light.params["GlowAsWorld"] = 1.0;
}

static std::size_t window_unit_limit() {
    static const bool old = campaign::native_switch("OMC_WINDOW_UNIT_LIMIT_OLD");
    return old ? MeleeModels::memory_limit() : 0;
}

bool FrontEnd::planet_picture_ready(const std::string& link, int kind) {
    switch (PlanetPicture(kind)) {
        case PlanetPicture::Contact: {
            if (!campaign_.mission_match) return true;
            const MissionCaption speaker = contact_speaker(*campaign_.mission_match, link);
            return models_.speaker_ready(store_, speaker.unit, speaker.model);
        }
        case PlanetPicture::Unit: return models_.unit_ready(store_, link, window_unit_limit());
        default: return models_.camera_ready(store_, link, link);
    }
}

ui::PaintImage FrontEnd::planet_window_picture(PlanetScreen& s, const std::string& link, int kind, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    std::string shows = std::to_string(kind) + "|" + link;
    if (PlanetPicture(kind) == PlanetPicture::Contact && campaign_.mission_match && !campaign::native_switch("OMC_PORTRAIT_FACE_OLD")) {
        const MissionCaption speaker = contact_speaker(*campaign_.mission_match, link);
        shows += "|" + speaker.unit + "|" + speaker.model;
    }
    PlanetScreen::Picture& pic = s.pictures[shows];
    const auto shown = [&pic]() -> ui::PaintImage {
        if (pic.rgba.size() != std::size_t(pic.w) * pic.h * 4 || pic.rgba.empty()) return {};
        return {pic.w, pic.h, &pic.rgba};
    };
    constexpr double kStepMs = 1000.0 / 20.0;
    const bool sized = pic.w == std::uint32_t(w) && pic.h == std::uint32_t(h);
    if (sized && s.clock_ms - pic.at_ms < kStepMs) return shown();
    if (!planet_picture_ready(link, kind)) return shown();
    pic.at_ms = s.clock_ms;
    std::vector<std::uint8_t> img;
    const PlanetPicture what = PlanetPicture(kind);
    try {
        if (what == PlanetPicture::Contact) {
            const MissionCaption speaker = contact_speaker(*campaign_.mission_match, link);
            img = std::move(skirmish_->mission_portrait_image(speaker, w, h).rgba);
            PlanetWindow::tint(img, campaign_.mission_match->script().planet_panel().contact_tint);
        } else if (what == PlanetPicture::Unit) {
            img = planet_window_unit(link, w, h, float(s.clock_ms));
        } else if (what == PlanetPicture::Icon && backdrop_.scene_renderer && !campaign::native_switch("OMC_PLANET_LOOK_OLD")) {
            img = planet_window_icon(link, w, h, float(s.clock_ms));
        } else if (backdrop_.renderer) {
            if (const MeleeModels::Portrait* p = models_.camera_model(store_, link, link)) {
                const float keep = portrait_time_ms();
                portrait_time_ms() = std::max(1.0f, float(s.clock_ms) * p->anim_speed);
                const float fovy = backdrop_fovy(p->fov_rad, w, h);
                data::EnvLight light = p->light;
                if (!light.found && !std::getenv("OMC_PLANET_FRAME_OLD")) {
                    light = data::resolve_environment_light(cat_, "default");
                    light.params["ExposureAsAuthored"] = 1.0;
                }
                if (what == PlanetPicture::Planet) sky_glow(light);
                img = backdrop_.renderer(store_, p->model, fovy, p->cam_bone, p->znear, p->zfar, std::uint32_t(w), std::uint32_t(h),
                                         light.found ? &light : nullptr);
                portrait_time_ms() = keep;
            }
        }
    } catch (const std::exception&) {
        img.clear();
    }
    if (img.size() == std::size_t(w) * std::size_t(h) * 4) {
        pic.rgba = std::move(img);
        pic.w = std::uint32_t(w);
        pic.h = std::uint32_t(h);
    }
    return shown();
}

std::vector<std::uint8_t> FrontEnd::planet_window_icon(const std::string& link, int w, int h, float time_ms) {
    const MeleeModels::Portrait* p = models_.camera_model(store_, link, link);
    if (!p || p->cam_bone < 0) return {};
    CutsceneActorPose pose;
    pose.model = &p->model;
    pose.time_ms = std::max(1.0f, time_ms * p->anim_speed);
    const std::vector<render::Mat4> bones = render::pose_world(p->model, 0u, pose.time_ms);
    if (std::size_t(p->cam_bone) >= bones.size()) return {};
    const render::Mat4& m = bones[std::size_t(p->cam_bone)];
    render::Camera cam;
    cam.eye = {m.m[12], m.m[13], m.m[14]};
    cam.center = {cam.eye.x - m.m[8], cam.eye.y - m.m[9], cam.eye.z - m.m[10]};
    cam.up = {m.m[4], m.m[5], m.m[6]};
    cam.fovy = 2.0f * std::atan(std::tan(p->fov_rad * 0.5f) * float(h) / float(w));
    if (p->znear > 0.0f) cam.znear = p->znear;
    if (p->zfar > cam.znear) cam.zfar = p->zfar;
    cam.transparent_clear = true;
    return backdrop_.scene_renderer(store_, {pose}, cam, std::uint32_t(w), std::uint32_t(h), p->light.found ? &p->light : nullptr);
}

std::vector<std::uint8_t> FrontEnd::planet_window_unit(const std::string& unit, int w, int h, float time_ms, float turned) {
    if (!backdrop_.scene_renderer) return {};
    if (!models_.model_for(unit) && !models_.missing_unit(unit)) models_.ensure_all(store_, {unit}, window_unit_limit());
    const formats::Model* model = models_.model_for(unit);
    if (!model) return {};
    constexpr float kPitch = 0.6f, kFov = 0.4854f;
    const float kTurn = 0.35f + turned;
    const float kViewHeight = std::getenv("OMC_PLANET_FRAME_OLD") ? 2.2f : 2.83f;
    CutsceneActorPose pose;
    pose.model = model;
    pose.time_ms = time_ms;
    pose.team = team_colour_for(&cat_, 1, false);
    const float mid = 0.45f, far = 0.5f * kViewHeight / std::tan(kFov * 0.5f);
    render::Camera cam;
    cam.fovy = kFov;
    cam.center = {0.0f, 0.0f, mid};
    cam.eye = {far * std::cos(kPitch) * std::sin(kTurn), -far * std::cos(kPitch) * std::cos(kTurn), mid + far * std::sin(kPitch)};
    cam.up = {0.0f, 0.0f, 1.0f};
    cam.znear = 0.1f;
    cam.zfar = 100.0f;
    cam.transparent_clear = true;
    data::EnvLight light = data::resolve_environment_light(cat_, "default");
    light.params["ExposureAsAuthored"] = 1.0;
    return backdrop_.scene_renderer(store_, {pose}, cam, std::uint32_t(w), std::uint32_t(h), &light);
}

bool FrontEnd::planet_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    PlanetScreen& s = *campaign_.planets;
    if (!campaign_.mission_match || !skirmish_ || !retail_) return false;
    const RetailGlue::SkinScope skin(*retail_, "Terr");
    const PlanetPictures pictures = [&](PlanetPicture kind, const std::string& link, int w, int h) { return planet_window_picture(s, link, int(kind), w, h); };
    const auto subtitles = [&](std::vector<std::uint8_t>& to) {
        if (skirmish_->mission_hooks().subtitle_hidden) return;
        for (const MissionCaption& c : campaign_.mission_match->text().captions)
            if (!c.text.empty() && !s.window.menu_open()) s.window.subtitle(*retail_, strip_text_markup(c.speaker), spoken_text(c.text), to, view_w, view_h);
    };
    return s.window.paint(*retail_, campaign_.mission_match->script().planet_panel(), pictures, out, view_w, view_h, subtitles);
}

bool FrontEnd::story_window_alone(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.planets || !campaign_.planets->covers || skirmish_->pause_menu_open()) return false;
    PlanetScreen& s = *campaign_.planets;
    const bool shown = s.window_open || s.store_open || s.report_open || s.research_open || s.troops_open;
    if (!shown || question_over_panel() || !canvas_alone(view_w, view_h)) return s.covers = false;
    skirmish_->mission_hooks().window_covers = true;
    skirmish_->build_overlay(view_w, view_h, out);
    skirmish_->mission_hooks().window_covers = false;
    render::CanvasNews& news = render::menu_layers().news;
    news.wanted = true;
    story_planet_paint(view_w, view_h, out);
    news.wanted = false;
    return s.covers;
}

void FrontEnd::story_planet_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.planets || !view_w || !view_h) return;
    PlanetScreen& s = *campaign_.planets;
    bool drawn = false;
    const auto painted = [&](const auto& paint) {
        const bool done = !s.whole(backdrop_.ahead.get(), MenuAhead::kPaint, view_w, view_h, [&] { drawn = paint(); }) || drawn;
        render::menu_layers().canvas_covers = s.covers = drawn;
        return done;
    };
    if (s.window_open && painted([&] { return planet_window_paint(view_w, view_h, out); })) return;
    if (!s.open) return;
    if ((s.store_open || s.troops_open) && retail_) {
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        const PlanetPictures pictures = [&](PlanetPicture kind, const std::string& link, int w, int h) { return planet_window_picture(s, link, int(kind), w, h); };
        if (painted([&] { return s.store_open ? s.store.paint(*retail_, s.model, pictures, out, view_w, view_h) : s.troops.paint(*retail_, s.model, pictures, out, view_w, view_h); })) return;
    }
    if (s.report_open && retail_) {
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        if (painted([&] { return s.report.paint(*retail_, s.model, out, view_w, view_h); })) return;
    }
    if (s.research_open && retail_) {
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        if (painted([&] { return s.research.paint(*retail_, s.model, out, view_w, view_h); })) return;
    }
    s.view.paint(s.model, s.rgba);
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (s.rgba.size() != bytes) return;
    if (out.size() != bytes) out.assign(bytes, 0);
    for (std::size_t i = 0; i < bytes; i += 4) {
        const int a = s.rgba[i + 3];
        if (!a) continue;
        const int under = out[i + 3] * (255 - a) / 255, all = a + under;
        for (std::size_t c = 0; c < 3; ++c) out[i + c] = std::uint8_t((s.rgba[i + c] * a + out[i + c] * under) / all);
        out[i + 3] = std::uint8_t(all);
    }
}

std::string FrontEnd::story_next_path() const {
    if (campaign_.last_transition.next_map.empty()) return {};
    return next_mission_path(load_.match_map_path, campaign_.last_transition.next_map);
}

bool FrontEnd::story_go(const std::string& path, const char* via) {
    if (!mission_map_present(path) || !router_.edge_for(via)) return false;
    const bool named = !campaign_.last_transition.loading_image.empty() && !campaign::native_switch("OMC_LOADING_NAMED_OLD");
    const bool script_page = path == story_next_path() && (named || !campaign_.last_loading.empty()) && !campaign::native_switch("OMC_LOADING_LAYOUT_OLD");
    read_campaign_flows();
    campaign_.camp_pick.clear();
    const std::string want = folded(path);
    for (std::size_t i = 0; i < campaign_.camp_flows.size(); ++i)
        for (const campaign::MissionInfo& m : campaign_.camp_flows[i].missions)
            if (campaign_.camp_pick.empty() && folded(m.map_path) == want) {
                campaign_.camp_sel = int(i);
                campaign_.camp_pick = m.id;
            }
    campaign_.mission_map_path = path;
    campaign_.camp_active = true;
    campaign_.room_page.reset();
    if (is_story_map(store_, path)) campaign_.take_saved_difficulty();
    if (is_story_map(store_, path) && !campaign::native_switch("OMC_ROOM_LOADING_OLD")) campaign_.room_page = room_loading_page(store_, path);
    if (script_page) {
        campaign::MissionInfo page = campaign_.room_page ? *campaign_.room_page : campaign_.picked() ? *campaign_.picked() : campaign::MissionInfo{};
        page.map_path = path;
        campaign_.room_page = next_loading_page(std::move(page), campaign_.last_transition, campaign_.last_loading);
    }
    campaign_.restarting = false;
    load_.api_map_bytes.clear();
    recordings_.replay_pending = false;
    load_.match_seed = new_match_seed();
    load_.match_error.clear();
    host_.last_outcome = MatchResult::Outcome::Ongoing;
    lobby_.setup_screen = ScreenId::Campaign;
    load_.restart();
    if (!shell::mission_archive_old() && is_story_map(store_, path)) save_campaign_room(path);
    return router_.follow(via);
}

static bool lost_mission_leads_on(MatchResult::Outcome outcome) {
    return outcome == MatchResult::Outcome::Defeat && !campaign::native_switch("OMC_ABORT_SHIP_OLD");
}

void FrontEnd::leave_victory(bool again) {
    if (!campaign_.mission_match || !campaign_.camp_active) return;
    campaign::MissionScript& script = campaign_.mission_match->script();
    const bool lost = !again && lost_mission_leads_on(host_.last_outcome);
    if (!lost && host_.last_outcome != MatchResult::Outcome::Victory) return;
    if (!lost && !again) ending_prepare();
    if (!lost) {
        script.hand_over_banks();
        if (!script.leave_victory_panel(again, campaign_.camp_difficulty)) return;
        if (!again && !script.bank_write_failures() && !campaign::native_switch("OMC_QUIT_VICTORY_ROOM_OLD")) campaign::forget_room_banks(campaign_bank_dir());
        campaign_.mission_match->victory_left = true;
        if (!script.ending_open() && !script.bank_write_failures()) campaign::drop_reward_note(campaign_bank_dir());
    }
    keep_transition(script);
}

void FrontEnd::keep_transition(const campaign::MissionScript& script) {
    campaign_.last_transition = script.transition();
    campaign_.keep_script_pages(script);
    if (script.next_difficulty() > 0) campaign_.camp_difficulty = script.next_difficulty();
}

void FrontEnd::keep_quit_victory() {
    if (!campaign_.mission_match || !campaign_.camp_active || campaign_.story_match || campaign_.mission_match->victory_left) return;
    if (host_.last_outcome != MatchResult::Outcome::Victory || campaign::native_switch("OMC_QUIT_VICTORY_OLD")) return;
    campaign::MissionScript& script = campaign_.mission_match->script();
    script.hand_over_banks();
    script.leave_victory_panel(false, campaign_.camp_difficulty);
    if (script.bank_write_failures()) return;
    campaign::drop_reward_note(campaign_bank_dir());
    if (!campaign::native_switch("OMC_QUIT_VICTORY_ROOM_OLD")) campaign::forget_room_banks(campaign_bank_dir());
}

void FrontEnd::note_open_victory() {
    if (!campaign_.mission_match || !campaign_.camp_active || campaign_.story_match || host_.last_outcome != MatchResult::Outcome::Victory) return;
    if (campaign::native_switch("OMC_QUIT_VICTORY_OLD") || campaign::native_switch("OMC_KILLED_VICTORY_OLD")) return;
    campaign::RewardNote note;
    if (!campaign_.mission_match->reward_ahead(campaign_.camp_difficulty, note)) return;
    const std::string next = note.next_map.empty() ? std::string() : next_mission_path(load_.match_map_path, note.next_map);
    if (!next.empty() && !shell::mission_archive_old() && is_story_map(store_, next)) note.room = next;
    if (!campaign::write_reward_note(campaign_bank_dir(), note)) fx_.toast(omc::platform::why_not_written(campaign_bank_dir(), omc::platform::last_unwritten(), kFileNotWritten), true);
}

bool FrontEnd::story_continue() {
    if (story_client_old() || !campaign_.camp_active) return false;
    if (host_.last_outcome != MatchResult::Outcome::Victory && !lost_mission_leads_on(host_.last_outcome)) return false;
    const std::string path = story_next_path();
    if (path.empty() || !is_story_map(store_, path)) return false;
    campaign::forget_room_banks(campaign_bank_dir());
    return story_go(path, "Continue to story");
}

void FrontEnd::story_begin() {
    campaign_.story_match = !story_client_old() && campaign_.mission_match && is_story_map(store_, load_.match_map_path);
    if (campaign_.story_match) campaign_.camp_active = true;
}

void FrontEnd::story_finish() {
    campaign_.mission_match->script().hand_over_banks();
    host_.last_outcome = skirmish_->outcome();
    campaign_.last_transition = campaign_.mission_match->script().transition();
    campaign_.keep_script_pages(campaign_.mission_match->script());
    const int difficulty = campaign_.mission_match->script().next_difficulty();
    const std::string path = story_next_path();
    if (!path.empty()) {
        campaign_.story_match = false;
        if (!campaign::native_switch("OMC_ROOM_LEFT_BANKS_OLD")) campaign::forget_room_banks(campaign_bank_dir());
    }
    release_match();
    if (difficulty > 0) campaign_.camp_difficulty = difficulty;
    if (!path.empty() && story_go(path, "story map leads on")) return;
    leave_mission();
    router_.follow("story map closed");
}

bool FrontEnd::side_map_over() const {
    return campaign_.mission_match && !campaign_.ending && skirmish_->outcome() != MatchResult::Outcome::Ongoing &&
           side_map_leads_back(campaign_.camp_active, campaign_.picked() != nullptr, skirmish_->replay_active(), campaign_.story_match);
}

void FrontEnd::side_map_finish() {
    host_.last_outcome = skirmish_->outcome();
    record_match_replay();
    campaign_.last_transition = campaign_.mission_match->script().transition();
    leave_victory(false);
    campaign_.ending.reset();
    release_match();
    const std::string path = story_next_path();
    if (!path.empty() && is_story_map(store_, path)) {
        campaign::forget_room_banks(campaign_bank_dir());
        if (story_go(path, "story map leads on")) return;
    }
    read_campaign_flows();
    shell::ShellCtx ctx{*this, settings_, fx_, router_};
    if (ctx.continue_to_room("story map leads on")) return;
    leave_mission();
    router_.follow("story map closed");
}

void FrontEnd::story_view_camera(float aspect, render::Camera& cam) {
    if (!skirmish_ || !skirmish_->story_view()) return;
    const std::uint32_t id = skirmish_->story_model_unit();
    const auto& poses = skirmish_->pick_poses();
    if (id < poses.size() && id < skirmish_->world().units().size() && poses[id].model) {
        const MeleeModels::Portrait* p = models_.camera_model(store_, skirmish_->world().units()[id].catalog_id, std::string(), skirmish_->story_model_name());
        if (p && p->cam_bone >= 0) {
            const std::vector<render::Mat4> bones =
                render::pose_world(p->model, poses[id].seq >= 0 ? std::uint32_t(poses[id].seq) : 0u, poses[id].time_ms);
            if (std::size_t(p->cam_bone) < bones.size()) {
                const render::Mat4 m = poses[id].world * bones[std::size_t(p->cam_bone)];
                render::Camera c = cam;
                c.eye = {m.m[12], m.m[13], m.m[14]};
                c.center = {c.eye.x - m.m[8], c.eye.y - m.m[9], c.eye.z - m.m[10]};
                const float ul = std::sqrt(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]);
                if (ul > 1e-6f) c.up = {m.m[4] / ul, m.m[5] / ul, m.m[6] / ul};
                if (const float f = MeleeModels::story_fovy(*p, poses[id].seq >= 0 ? std::uint32_t(poses[id].seq) : 0u, poses[id].time_ms); f > 0.01f) c.fovy = room_fovy(f, aspect);
                if (p->znear > 0.0f) c.znear = p->znear;
                if (p->zfar > c.znear) c.zfar = p->zfar;
                const MeleeModels::Focus dof = MeleeModels::camera_focus(*p, poses[id].seq >= 0 ? std::uint32_t(poses[id].seq) : 0u, poses[id].time_ms);
                film_dof(c, dof.amount, dof.focus, dof.start, dof.end);
                skirmish_->set_story_model_camera(c);
                campaign_.room_seen = true;
            }
        }
    }
    if (const render::Camera* c = skirmish_->story_model_camera()) cam = *c;
}

void FrontEnd::story_light() {
    if (!campaign_.mission_match || !skirmish_) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    RoomLight& light = campaign_.room_light;
    if (!light.follows(campaign_.mission_match)) light.begin(campaign_.mission_match, load_.current_env);
    const std::string id = data::light_for_level(cat_, script.story_lighting(), int(render::render_quality().lighting_level));
    if ((skirmish_->story_view() || !campaign::native_switch("OMC_MISSION_LIGHT_OLD")) && !id.empty() && id != light.base().light_id) {
        data::EnvLight env = data::resolve_environment_light(cat_, id);
        if (env.found && env.light_id == id) {
            env.params["EngineZOffset"] = load_.current_env.param("EngineZOffset", 0.0);
            light.set_light(std::move(env), double(script.lighting_since()), double(script.lighting_ticks()));
        }
    }
    light.show(cat_, script.hub_view().fog, script.room_state(), skirmish_->mission_hooks().room_now(), load_.current_env);
}

void FrontEnd::story_leave() {
    if (campaign_.planets) campaign_.planets->close_windows();
    if (campaign_.planets && !campaign::native_switch("OMC_STAR_WINDOW_KEPT_OLD")) close_star_window();
    campaign_.ending.reset();
    campaign_.scene_films.reset();
    if (campaign_.story_match && campaign_.mission_match && !scene_is_kept()) campaign_.mission_match->script().leave_story();
    campaign_.story_match = false;
}

void FrontEnd::story_camera(bool stays, float aspect, render::Camera& cam) {
    const std::optional<render::Camera> before = campaign_.story_cam;
    campaign_.story_cam.reset();
    if (!stays || !skirmish_) return;
    campaign_.room_seen = false;
    story_view_camera(aspect, cam);
    trace_room(cam);
    if (!campaign_.mission_match) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::RoomState& room = script.room_state();
    const std::int32_t player = script.script_player(std::max(0, skirmish_->human_player()));
    const double tick = skirmish_->mission_hooks().room_now();
    if (skirmish_->story_view()) {
        const auto request = room.cameras.find(player);
        campaign_.room_blend.show(request == room.cameras.end() ? nullptr : &request->second, tick, before, cam);
        const auto look = script.hub_view().looks.find(player);
        if (look != script.hub_view().looks.end())
            look_in_room(look->second, tick, skirmish_->ground_z_at(float(look->second.x), float(look->second.y)), cam);
    }
    campaign_.story_cam = cam;
    if (campaign::native_switch("OMC_CAMERA_SHAKE_OLD")) return;
    const auto& shakes = script.hub_view().shakes;
    if (const auto shake = shakes.find(player); shake != shakes.end()) shake_camera(shake->second, tick, *campaign_.story_cam);
    cam = *campaign_.story_cam;
}

void FrontEnd::story_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    story_dialog_paint(view_w, view_h, out);
    story_overlay_paint(view_w, view_h, out);
    if (skirmish_ && skirmish_->mission_hooks().bar_on_top && out.size() == std::size_t(view_w) * view_h * 4) skirmish_->room_overlay(view_w, view_h, out, true);
    story_planet_paint(view_w, view_h, out);
    if (question_over_panel()) story_dialog_paint(view_w, view_h, out);
}

void FrontEnd::keep_awards() {
    if (!campaign_.camp_active || !campaign_.mission_match || skirmish_->replay_active()) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const std::vector<std::string>& awarded = script.victory_panel().awarded;
    shell::keep_awards(settings_, awarded, static_cast<long long>(wall_time()));
    if (!awards_fresh_ && awards_kept_ == awarded.size() && award_counts_kept_ == script.natives().award_counts) return;
    awards_fresh_ = false;
    awards_kept_ = awarded.size();
    award_counts_kept_ = script.natives().award_counts;
    read_achievements();
    shell::keep_award_counts(settings_, ach_catalog_, award_counts_kept_, static_cast<long long>(wall_time()));
}

void FrontEnd::record_mission_win() {
    if (campaign_.camp_active && campaign_.mission_match)
        for (const std::string& id : shell::mission_award_old() ? campaign_.mission_match->script().victory_panel().achievements
                                                                : campaign_.mission_match->script().victory_panel().awarded)
            settings_.earn_achievement(id, static_cast<long long>(wall_time()));
    if (!campaign_.camp_active || host_.last_outcome != MatchResult::Outcome::Victory || campaign_.camp_pick.empty()) return;
    if (shell::mission_archive_old()) return;
    add_campaign_record(campaign_.camp_pick, campaign_.camp_difficulty, int(skirmish_->world().tick() / sim::World::kTicksPerSecond));
}

namespace shell {

std::string ShellCtx::campaign_room() {
    const std::string room = load_campaign_room();
    return in_picked_campaign(room) ? room : std::string();
}

bool ShellCtx::in_picked_campaign(const std::string& map_path) {
    const std::vector<campaign::CampaignFlow>& flows = campaign_flows();
    if (map_path.empty() || fe.campaign_.camp_sel < 0 || std::size_t(fe.campaign_.camp_sel) >= flows.size()) return false;
    const auto folder = [](std::string s) {
        for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
        return s.substr(0, s.rfind('/') + 1);
    };
    for (const campaign::MissionInfo& m : flows[std::size_t(fe.campaign_.camp_sel)].missions)
        if (!m.map_path.empty() && folder(m.map_path) == folder(map_path)) return fe.mission_map_present(map_path);
    return false;
}

std::string ShellCtx::left_game() {
    const LeftGame left = load_left_game();
    return !fe.skirmish_ && in_picked_campaign(left.map_path) ? left.save : std::string();
}

bool ShellCtx::continue_left_game() {
    const std::string save = left_game();
    std::string why;
    if (save.empty()) return false;
    if (fe.load_save(save, &why)) return true;
    forget_left_game();
    fe.fx_.toast(why, true);
    return false;
}

bool ShellCtx::begin_campaign(int difficulty) {
    const std::vector<campaign::CampaignFlow>& flows = campaign_flows();
    if (fe.campaign_.camp_sel < 0 || std::size_t(fe.campaign_.camp_sel) >= flows.size()) return false;
    const campaign::CampaignFlow flow = flows[std::size_t(fe.campaign_.camp_sel)];
    std::string room;
    for (const campaign::MissionInfo& m : flow.missions) {
        if (m.mission || m.map_path.empty() || !is_story_map(fe.store_, m.map_path) || !fe.mission_map_present(m.map_path)) continue;
        if (room.empty() || m.map_path < room) room = m.map_path;
    }
    if (room.empty()) return false;
    if (!campaign_shelf_old() && !put_campaign_aside(fe.campaign_, flow)) return false;
    for (const campaign::MissionInfo& m : flow.missions) fe.campaign_.camp_done.erase(m.id);
    save_campaign_progress(fe.campaign_.camp_done);
    if (campaign_shelf_old()) set_campaign_banks_aside();
    if (!campaign::native_switch("OMC_NEW_CAMPAIGN_LEFT_OLD")) forget_left_game();
    if (fe.campaign_.camp_shown.erase(flow.name)) save_campaign_shown(fe.campaign_.camp_shown);
    set_campaign_difficulty(difficulty);
    return fe.story_go(room, "Continue to story");
}

bool ShellCtx::continue_to_room(const char* via) {
    const std::string room = campaign_room();
    if (!room.empty()) forget_left_replay();
    return !room.empty() && fe.story_go(room, via);
}

}

}

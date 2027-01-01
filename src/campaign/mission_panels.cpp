#include <algorithm>
#include <cstdlib>
#include <string>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kPlanetHidden = 0;
constexpr int kContactDisabled = 0, kContactOff = 4;

bool input_old() {
    const char* e = std::getenv("OMC_PLANET_INPUT_OLD");
    return e && *e && *e != '0';
}

bool lone_old() {
    const char* e = std::getenv("OMC_LONE_PLANET_OLD");
    return e && *e && *e != '0';
}

bool dismiss_old() {
    const char* e = std::getenv("OMC_PLANET_DISMISS_OLD");
    return e && *e && *e != '0';
}

bool frames_old() {
    const char* e = std::getenv("OMC_STORY_FRAMES_OLD");
    return e && *e && *e != '0';
}

}

bool MissionScript::panel_frame_shown(const char* frame_const, std::int64_t fallback) const {
    if (!ui_frame_shown(1, frame_const, fallback)) return false;
    return frames_old() || ui_frames_.count(1000 + panel_frame(frame_const, fallback)) != 0;
}

std::int64_t MissionScript::panel_frame(const char* frame_const, std::int64_t fallback) const {
    const script::Value* v = rt_.vm().global(frame_const);
    return v && v->i >= 0 ? v->i : fallback;
}

MissionScript::Planet* MissionScript::planet(std::int64_t id) {
    for (Planet& p : planet_panel_.planets)
        if (p.id == id) return &p;
    return nullptr;
}

void MissionScript::pick_planet(int id) {
    if (planet_panel_.selected != id) {
        planet_panel_.contact_model.clear();
        planet_panel_.contact_tint = PlanetPanel::kNoTint;
    }
    planet_panel_.selected = id;
}

bool MissionScript::panel_portrait_model(std::int64_t portrait, const std::string& model) {
    if (portrait != kPlanetPortrait || native_switch("OMC_PLANET_PORTRAIT_OLD")) return false;
    planet_panel_.contact_model = model;
    return true;
}

bool MissionScript::panel_portrait_tint(std::int64_t portrait, const DialogColor& color) {
    if (portrait != kPlanetPortrait || native_switch("OMC_PLANET_PORTRAIT_OLD")) return false;
    planet_panel_.contact_tint = std::uint32_t(color.r) << 16 | std::uint32_t(color.g) << 8 | color.b;
    return true;
}

bool MissionScript::launch_planet(int id, int difficulty) {
    const Planet* p = planet(id);
    if (!p || (!input_old() && (!planet_panel_shown() || (p->state == kPlanetHidden && (lone_old() || planet_panel_.selected != id)) || question_open()))) return false;
    if (!planet_panel_.dismiss_enabled && !dismiss_old()) return false;
    pick_planet(id);
    panel_difficulty_ = difficulty;
    note_window_left();
    script::EventContext ev;
    ev.player = 1;
    ev.target = id;
    ev.property = difficulty;
    return rt_.fire("PlanetMissionLaunched", [](const script::EventReg&) { return true; }, ev) > 0;
}

bool MissionScript::select_planet(int id) {
    const Planet* p = planet(id);
    if (!planet_panel_shown() || !p) return false;
    if (!input_old() && (p->state == kPlanetHidden || planet_panel_.selected == id || question_open())) return false;
    pick_planet(id);
    script::EventContext ev;
    ev.player = 1;
    ev.target = id;
    rt_.fire("PlanetMissionSelected", [id](const script::EventReg& r) { return r.args.size() < 3 || r.args[2].i <= 0 || r.args[2].i == id; }, ev);
    return true;
}

bool MissionScript::press_planet_contact() {
    if (!planet_panel_shown()) return false;
    const int state = planet_panel_.contact_state;
    if (!input_old() && (state == kContactDisabled || state == kContactOff || question_open())) return false;
    script::EventContext ev;
    ev.player = 1;
    return rt_.fire("PlanetPanelReplayPressed", [](const script::EventReg&) { return true; }, ev) > 0;
}

bool MissionScript::planet_panel_ready() {
    if (!planet_panel_shown()) return false;
    script::EventContext ev;
    ev.player = 1;
    return rt_.fire("PlanetPanelBirthComplete", [](const script::EventReg&) { return true; }, ev) > 0;
}

bool MissionScript::planet_panel_shown() const {
    if (!panel_frame_shown("c_syncFrameTypePlanetPanel", 8)) return false;
    return !planet_panel_.planets.empty() || (!native_switch("OMC_STAR_WINDOW_EMPTY_OLD") && ui_frames_named_.count(1000 + panel_frame("c_syncFrameTypePlanetPanel", 8)));
}

bool MissionScript::cancel_planet_panel() {
    if (!planet_panel_shown() || !planet_panel_.back_enabled || (!input_old() && question_open())) return false;
    note_window_left();
    script::EventContext ev;
    ev.player = 1;
    if (rt_.fire("PlanetPanelCanceled", [](const script::EventReg&) { return true; }, ev) == 0)
        set_ui_frame_visible(1, panel_frame("c_syncFrameTypePlanetPanel", 8), false);
    return true;
}

void MissionScript::bind_panels() {
    const char* old = std::getenv("OMC_STORY_PANEL_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();

    vm.bind_since(script::kRunVersion, "StoryCreatePlanetPanel", [this](NativeCall&) {
        planet_panel_.created = true;
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetCreate", [this](NativeCall& c) {
        Planet p;
        p.id = ++planet_ids_;
        p.state = int(c.i(1));
        planet_panel_.planets.push_back(std::move(p));
        return Value::of_int(planet_ids_);
    });
    vm.bind_since(script::kRunVersion, "PlanetLastCreated", [this](NativeCall&) {
        return Value::of_int(planet_panel_.planets.empty() ? 0 : planet_panel_.planets.back().id);
    });
    vm.bind_since(script::kRunVersion, "PlanetDestroyAll", [this](NativeCall&) {
        planet_panel_.planets.clear();
        planet_panel_.selected = -1;
        pick_planet(0);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetDestroy", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        auto& all = planet_panel_.planets;
        all.erase(std::remove_if(all.begin(), all.end(), [id](const Planet& p) { return p.id == id; }), all.end());
        if (planet_panel_.selected == id) pick_planet(0);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetSetState", [this](NativeCall& c) {
        if (Planet* p = planet(c.i(0))) p->state = int(c.i(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetSetSelected", [this](NativeCall& c) {
        if (input_old() || c.i(1) == 0 || planet(c.i(1))) pick_planet(int(c.i(1)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetClearSelected", [this](NativeCall&) {
        pick_planet(0);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetGetSelected", [this](NativeCall&) { return Value::of_int(planet_panel_.selected); });

    static const char* const kTexts[] = {
        "PlanetName", "PlanetText", "PlanetModelLink", "BackgroundModelLink", "TooltipText", "DescriptionText",
        "MissionName", "MissionTitle", "PrimaryObjectiveTitle", "PrimaryObjectiveText", "SecondaryObjectiveTitle",
        "SecondaryObjectiveText", "RewardTitle", "RewardText", "ResearchTitle", "ResearchText", "BonusTitle",
        "BonusText", "TechnologyTitle", "TechnologyName", "TechnologyText", "TechnologyTooltipText",
        "TechnologyUnitLink", "TechnologyIconFilePath", "ContactName", "ContactTitle", "ContactTooltipText",
        "ContactModelLink", "ContactActorLink"};
    for (const char* key : kTexts)
        vm.bind_since(script::kRunVersion, std::string("PlanetSet") + key, [this, key](NativeCall& c) {
            if (Planet* p = planet(c.i(0))) p->text[key] = c.s(1);
            return Value{};
        });

    vm.bind_since(script::kRunVersion, "PlanetPanelSetBackButtonEnabled", [this](NativeCall& c) {
        planet_panel_.back_enabled = c.b(1);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetPanelSetDismissButtonEnabled", [this](NativeCall& c) {
        planet_panel_.dismiss_enabled = c.b(1);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetPanelSetContactButtonState", [this](NativeCall& c) {
        planet_panel_.contact_state = int(c.i(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlanetPanelGetContactButtonState",
            [this](NativeCall&) { return Value::of_int(planet_panel_.contact_state); });
    vm.bind_since(script::kRunVersion, "PlanetPanelSetBackgroundImage", [this](NativeCall& c) {
        planet_panel_.background = c.s(1);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "EventPlanetPanelMissionSelected", [this](NativeCall& c) {
        return Value::of_int(!input_old() && c.th.ev.target > 0 ? c.th.ev.target : planet_panel_.selected);
    });
    vm.bind_since(script::kRunVersion, "EventPlanetPanelDifficultySelected", [this](NativeCall& c) {
        return Value::of_int(!input_old() && c.th.ev.target > 0 && c.th.ev.property >= 0 ? c.th.ev.property : panel_difficulty_);
    });
}

}

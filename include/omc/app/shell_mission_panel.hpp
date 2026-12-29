#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/shell_widgets.hpp"
#include "omc/campaign/flow.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app::shell {

struct ShellCtx;

struct MissionBriefingLine {
    std::string speaker, text, sound;
    int length_ms = 0;
};

struct MissionPanelData {
    std::string heading, name, objective, summary, reward;
    const IconAtlas::Icon* frame = nullptr;
    const IconAtlas::Icon* planet = nullptr;
    std::string contact_name, contact_tip;
    const IconAtlas::Icon* contact_portrait = nullptr;
    std::vector<MissionBriefingLine> briefing;
    std::string tech_name, tech_text;
    std::function<const IconAtlas::Icon*(int w, int h, float clock_ms)> tech_picture;
    std::vector<std::string> levels;

    bool has_contact() const { return !contact_name.empty() || contact_portrait || !briefing.empty(); }
    bool has_tech() const { return !tech_name.empty(); }
};

struct MissionVoice {
    std::function<int(const std::string& sound)> play;
    std::function<bool(int voice)> active;
    std::function<void(int voice)> stop;
};

struct MissionPanelResult {
    bool start = false, close = false;
    int level = 0;
};

struct MissionPanelGeom {
    float k = 1.0f, ox = 0.0f, oy = 0.0f;
    MissionPanelGeom(std::uint32_t view_w, std::uint32_t view_h);
    Rect at(float x, float y, float w, float h) const;
    int px(float v) const;
    Rect touch(Rect r) const;
};

MissionPanelResult mission_panel(Ui& ui, const MissionPanelData& d, int level, const MissionVoice& voice = {}, bool motion = true);

bool mission_panel_old();
bool screen_mission_panel(Ui& ui, ShellCtx& ctx);

std::map<campaign::MissionId, std::string> mission_planet_images(std::vector<std::string> scripts);
bool mission_has_reward_row(const campaign::CampaignFlow& flow, const campaign::MissionId& id);
std::vector<std::string> mission_campaign_scripts(const casc::Storage& store, const std::string& root);
std::string mission_asset_path(const casc::Storage& store, const campaign::CampaignFlow& flow, std::string file);

std::string mission_panel_frame_art();
std::string mission_objective(const campaign::MissionInfo& m);
std::string mission_reward(const campaign::MissionInfo& m);
std::string mission_contact_name(const campaign::MissionInfo& m);
std::string mission_contact_tip(const campaign::MissionInfo& m);
std::string mission_contact_portrait(const campaign::MissionInfo& m);
std::vector<MissionBriefingLine> mission_briefing(const campaign::MissionInfo& m);
std::string mission_tech_name(const campaign::MissionInfo& m);
std::string mission_tech_text(const campaign::MissionInfo& m);

ui::Rect loading_text_rect(const campaign::LoadingText& t, float view_w, float view_h, float scale);
draw::Fit loading_fit(int scale);
void mission_loading_picture(Ui& ui, Rect r, const IconAtlas::Icon* img, int scale = -1);

}

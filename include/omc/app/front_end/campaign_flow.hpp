#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/match_leave.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/mission_rerun.hpp"
#include "omc/app/profile_data.hpp"
#include "omc/app/room_view.hpp"
#include "omc/session/replay.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/render/scene.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

struct LastMission {
    std::string map, pick;
    bool campaign = false;
    int flow = 0;
};

class MissionMatch;
struct StoryDialogs;
struct PlanetScreen;
struct StoryOverlay;
struct EndingView;

std::optional<campaign::MissionInfo> room_loading_page(const casc::Storage& store, const std::string& map_path);
campaign::MissionInfo next_loading_page(campaign::MissionInfo page, const campaign::MissionScript::Transition& script,
                                        const campaign::LoadingLayout& layout);

struct CampaignFlow {
    std::optional<campaign::MissionInfo> room_page;
    void note_page(MissionRecord& m) const;
    void take_page(const MissionRecord& m);
    void read_flows(casc::Storage& store);
    void adopt_flows(std::vector<campaign::CampaignFlow> flows);
    const std::vector<ChallengeInfo>& read_challenges(casc::Storage& store);

    void select(int index);
    const campaign::MissionInfo* picked() const;
    bool done(const std::string& id) const { return camp_done.count(id) != 0; }
    bool open(const std::string& id) const;
    void enter(const std::string& map_path);
    void leave();
    void choose_last();
    void restore(casc::Storage& store, const OrderLog& log);
    MissionStart mission_start(const OrderLog* saved) const;
    void keep_result(bool won, const StatLog* counted, int player, const sim::ScoreKeeper* score = nullptr);
    bool take_bank_failure();
    void keep_script_pages(const campaign::MissionScript& script);

    MissionRerun rerun;
    bool resumed_decided = false;
    std::vector<campaign::WrittenBank> lost_try;
    bool bank_failure_shown = false;
    std::size_t purchases_kept = 0;
    float purchase_wait_ms = 0.0f;
    bool scene_kept = false, scene_was = false, scene_menu = false;
    LastMission last_mission;
    bool story_match = false;
    std::shared_ptr<StoryDialogs> story_dialogs;
    std::shared_ptr<PlanetScreen> planets;
    std::shared_ptr<StoryOverlay> story_overlay;
    std::shared_ptr<EndingView> ending;
    std::shared_ptr<EndingView> scene_films;
    std::optional<render::Camera> story_cam;
    std::vector<render::SceneInstance> scene_before;
    std::vector<std::uint8_t> held_picture;
    enum class Painted : std::uint8_t { Other, Loading, Room } painted = Painted::Other;
    bool picture_stays(std::chrono::steady_clock::time_point waits_since) const;
    bool held_quit = false;
    std::map<std::pair<std::int32_t, std::string>, std::chrono::steady_clock::time_point> films_asked;
    bool room_seen = false;
    std::string room_told;
    RoomLight room_light;
    RoomCameraBlend room_blend;
    std::vector<std::string> campaign_titles;
    bool campaigns_read = false;
    std::vector<ChallengeInfo> challenges;
    bool challenges_read = false;
    std::vector<campaign::CampaignFlow> camp_flows;
    bool camp_flows_read = false;
    int camp_sel = 0;
    int camp_view = 0;
    int camp_hover = -1;
    std::string camp_pick;
    int camp_difficulty = 2;
    bool page_open = false;
    void take_saved_difficulty();
    campaign::CompletedSet camp_done;
    bool camp_active = false;
    std::vector<MissionObjectiveRow> last_mission_objectives;
    MissionPanelRows last_mission_panel;
    campaign::MissionScript::Transition last_transition;
    campaign::LoadingLayout last_loading;
    std::map<std::string, campaign::CampaignShown> camp_shown;
    bool restarting = false;
    EndGameChoice end_choice = EndGameChoice::None;
    std::string mission_map_path;
    std::shared_ptr<MissionMatch> mission_match;
};

}

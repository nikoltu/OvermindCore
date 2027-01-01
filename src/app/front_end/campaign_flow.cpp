#include "omc/app/front_end/campaign_flow.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/campaign_shelf.hpp"
#include "omc/app/match_stats.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/sim/score.hpp"

namespace omc::app {

void CampaignFlow::read_flows(casc::Storage& store) {
    if (camp_flows_read) return;
    camp_flows_read = true;
    mend_campaign_change();
    try {
        camp_flows = campaign::load_campaign_flow(store);
        for (const std::string& id : load_campaign_progress()) camp_done.insert(id);
    camp_shown = load_campaign_shown();
    } catch (const std::exception&) {
        camp_flows.clear();
    }
}

void CampaignFlow::adopt_flows(std::vector<campaign::CampaignFlow> flows) {
    if (camp_flows_read) return;
    camp_flows_read = true;
    mend_campaign_change();
    camp_flows = std::move(flows);
    if (camp_flows.empty()) return;
    for (const std::string& id : load_campaign_progress()) camp_done.insert(id);
    if (!campaign::native_switch("OMC_CAMPAIGN_PAGE_OLD")) camp_shown = load_campaign_shown();
}

const std::vector<ChallengeInfo>& CampaignFlow::read_challenges(casc::Storage& store) {
    if (challenges_read) return challenges;
    challenges_read = true;
    for (int i = 0; i < int(std::size(install_ids::kChallengeMaps)); ++i) {
        ChallengeInfo e;
        e.category = i / 3;
        try {
            data::StringTable t;
            t.load(store.read_by_name(std::string(install_ids::kChallengeMapFolder) + install_ids::kChallengeMaps[i] + install_ids::kChallengeMapTail +
                                          install_ids::kLocalePackage + "/LocalizedData/GameStrings.txt"));
            if (const std::string* n = t.find("DocInfo/Name")) e.name = *n;
            if (const std::string* n = t.find("LoadingScreen/Tip")) e.tip = *n;
        } catch (const std::exception&) {
        }
        const std::size_t cut = e.name.find(" ///");
        if (cut != std::string::npos) e.name.erase(cut);
        if (!e.name.empty()) challenges.push_back(std::move(e));
    }
    return challenges;
}

MissionStart CampaignFlow::mission_start(const OrderLog* saved) const {
    MissionStart s;
    s.campaign_active = camp_active;
    if (camp_active && !camp_pick.empty()) {
        s.mission = camp_pick;
        if (camp_sel >= 0 && std::size_t(camp_sel) < camp_flows.size()) s.campaign = camp_flows[std::size_t(camp_sel)].name;
    }
    if (saved && saved->has_mission) s.saved = &saved->mission;
    return s;
}

void CampaignFlow::note_page(MissionRecord& m) const {
    m.page.reset();
    if (!room_page || room_page->map_path != mission_map_path || campaign::native_switch("OMC_SAVE_PAGE_OLD")) return;
    const campaign::MissionInfo& p = *room_page;
    const campaign::LoadingText& t = p.loading_text;
    m.page = LoadingNote{p.loading_image, p.title, p.subtitle, p.summary, t.text, last_loading.restart_help, p.loading_scale, t.anchor, t.x, t.y, t.w, t.h};
}

void CampaignFlow::take_page(const MissionRecord& m) {
    if (!m.page || campaign::native_switch("OMC_SAVE_PAGE_OLD")) return;
    const LoadingNote& n = *m.page;
    campaign::MissionInfo p;
    p.map_path = mission_map_path;
    p.loading_image = n.image;
    p.title = n.title;
    p.subtitle = n.subtitle;
    p.summary = n.summary;
    p.loading_text = {n.text, n.x, n.y, n.w, n.h, n.anchor};
    p.loading_scale = n.scale;
    room_page = std::move(p);
    last_loading.restart_help = n.help;
}

void CampaignFlow::restore(casc::Storage& store, const OrderLog& log) {
    const MissionRecord& m = log.mission;
    restarting = false;
    mission_map_path = log.map_id;
    take_page(m);
    camp_active = m.campaign_active;
    camp_pick = m.campaign_active ? m.mission : std::string();
    if (camp_active && m.difficulty > 0) camp_difficulty = std::min(4, int(m.difficulty));
    if (camp_pick.empty()) return;
    read_flows(store);
    for (std::size_t i = 0; i < camp_flows.size(); ++i)
        if (camp_flows[i].name == m.campaign) camp_sel = int(i);
}

void CampaignFlow::choose_last() {
    mission_map_path = last_mission.map;
    camp_active = last_mission.campaign;
    camp_pick = last_mission.pick;
    camp_sel = last_mission.flow;
}

void CampaignFlow::enter(const std::string& map_path) {
    restarting = false;
    mission_map_path = map_path;
    camp_active = true;
}

void CampaignFlow::leave() {
    if (!campaign::native_switch("OMC_LOADING_LEFT_OLD")) {
        last_transition = campaign::MissionScript::Transition{};
        last_loading = campaign::LoadingLayout{};
    }
    restarting = false;
    camp_active = false;
    mission_map_path.clear();
}

void CampaignFlow::take_saved_difficulty() {
    if (const int kept = saved_campaign_difficulty(); kept > 0) camp_difficulty = kept;
}

void CampaignFlow::select(int index) {
    if (index == camp_sel) return;
    camp_sel = index;
    camp_pick.clear();
}

const campaign::MissionInfo* CampaignFlow::picked() const {
    if (camp_sel < 0 || std::size_t(camp_sel) >= camp_flows.size() || camp_pick.empty()) return nullptr;
    return camp_flows[std::size_t(camp_sel)].mission(camp_pick);
}

bool CampaignFlow::open(const std::string& id) const {
    if (camp_sel < 0 || std::size_t(camp_sel) >= camp_flows.size()) return false;
    const campaign::CampaignFlow& f = camp_flows[std::size_t(camp_sel)];
    const campaign::MissionInfo* m = f.mission(id);
    if (!m || !m->mission || m->map_path.empty()) return false;
    return done(id) || f.available(id, camp_done);
}

void CampaignFlow::keep_script_pages(const campaign::MissionScript& script) {
    constexpr int kHuman = 1;
    const campaign::ScreenState& screens = script.hub_view().screens;
    last_loading = screens.loading;
    const std::map<std::string, campaign::CampaignShown>& told = screens.campaigns.of(kHuman);
    if (told.size() != 1 || !camp_active || camp_sel < 0 || std::size_t(camp_sel) >= camp_flows.size()) return;
    campaign::CampaignShown shown = told.begin()->second;
    std::replace(shown.image.begin(), shown.image.end(), '\\', '/');
    camp_shown[camp_flows[std::size_t(camp_sel)].name] = shown;
    save_campaign_shown(camp_shown);
}

static std::string tracked_value(const std::string& id, const StatLog* counted, int player, const sim::ScoreKeeper* score) {
    static const std::pair<const char*, StatTotal> kKnown[] = {{"UnitsKilledCount", StatTotal::UnitsKilled},
                                                               {"UnitsTrainedCount", StatTotal::UnitsTrained},
                                                               {"UnitsLostCount", StatTotal::UnitsLost},
                                                               {"StructuresBuiltCount", StatTotal::StructuresBuilt},
                                                               {"StructuresKilledCount", StatTotal::StructuresRazed},
                                                               {"StructuresLostCount", StatTotal::StructuresLost}};
    for (const auto& [name, total] : kKnown)
        if (counted && id == name) return std::to_string(std::llround(counted->total(player, total)));
    static const bool old = std::getenv("OMC_VICTORY_COUNTER_OLD") != nullptr;
    static const std::pair<const char*, std::int32_t sim::PlayerScore::*> kScored[] = {{"UnitsProduced", &sim::PlayerScore::units_produced},
                                                                                       {"MineralsCurrent", &sim::PlayerScore::minerals},
                                                                                       {"VespeneCurrent", &sim::PlayerScore::gas}};
    for (const auto& [name, field] : kScored)
        if (!old && score && id == name && player >= 0 && std::size_t(player) < score->players()) return std::to_string(score->player(player).*field);
    return {};
}

void CampaignFlow::keep_result(bool won, const StatLog* counted, int player, const sim::ScoreKeeper* score) {
    last_mission_objectives.clear();
    last_mission_panel = MissionPanelRows{};
    last_transition = mission_match ? mission_match->script().transition() : campaign::MissionScript::Transition{};
    last_loading = campaign::LoadingLayout{};
    if (mission_match) keep_script_pages(mission_match->script());
    if (mission_match) {
        const campaign::MissionScript::VictoryPanel& vp = mission_match->script().victory_panel();
        last_mission_panel.shown = vp.shown;
        for (const auto& kv : vp.text) last_mission_panel.text[kv.first] = kv.first == "Background" || kv.first == "SummaryBackground" || kv.first == "PlanetModel" ? kv.second : strip_text_markup(kv.second);
        last_mission_panel.achievements = vp.achievements;
        std::size_t next = 0;
        const auto tracked_until = [&](std::size_t line) {
            for (; next < vp.tracked.size() && std::size_t(std::max(0, vp.tracked_at[next])) <= line; ++next)
                if (const std::string n = tracked_value(vp.tracked[next], counted, player, score); !n.empty())
                    last_mission_panel.stats.emplace_back("@ScoreValue/Name/" + vp.tracked[next], n);
                else last_mission_panel.uncounted.push_back(vp.tracked[next]);
        };
        for (const auto& st : vp.stats) {
            tracked_until(std::size_t(&st - vp.stats.data()));
            last_mission_panel.stats.emplace_back(strip_text_markup(st.first), strip_text_markup(st.second));
        }
        tracked_until(vp.stats.size());
    }
    if (mission_match)
        for (const campaign::MissionScript::Objective& o : mission_match->script().objectives()) {
            if (o.destroyed || !mission_match->script().objective_shown(std::int64_t(&o - mission_match->script().objectives().data()) + 1, 1) || o.state <= 0 || o.name.empty()) continue;
            last_mission_objectives.push_back({strip_text_markup(o.name), o.state, o.primary});
        }
    std::stable_sort(last_mission_objectives.begin(), last_mission_objectives.end(),
                     [](const MissionObjectiveRow& a, const MissionObjectiveRow& b) { return a.primary && !b.primary; });
    if (camp_active && won && !camp_pick.empty()) {
        camp_done.insert(camp_pick);
        save_campaign_progress(camp_done);
    }
}

bool CampaignFlow::take_bank_failure() {
    if (bank_failure_shown || !mission_match || mission_match->script().bank_write_failures() == 0) return false;
    bank_failure_shown = true;
    return true;
}

}

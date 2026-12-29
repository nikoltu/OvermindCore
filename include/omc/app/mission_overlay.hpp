#pragma once

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "omc/app/mission_text.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/campaign/mission_load.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/sim/world.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::data {
class Catalog;
}

namespace omc::app {

bool is_mission_map_path(const std::string& path);
std::string strip_text_markup(const std::string& s);
MissionText mission_text_of(const campaign::MissionScript& ms, int script_player = 1);
bool mission_match_old();
std::string campaign_bank_dir();
std::string next_mission_path(const std::string& current_map_path, const std::string& next_map);
bool is_story_map(const casc::Storage& store, const std::string& map_path);
void set_campaign_bank_root(const std::string& profile_dir);
campaign::CompletedSet load_campaign_progress();
void save_campaign_progress(const campaign::CompletedSet& done);
void set_campaign_banks_aside();

struct CampaignRecord {
    std::string mission;
    int difficulty = 0;
    int seconds = 0;
};
std::vector<CampaignRecord> load_campaign_records();
void add_campaign_record(const std::string& mission, int difficulty, int seconds);
std::string load_campaign_room();
void save_campaign_room(const std::string& map_path);
std::map<std::string, campaign::CampaignShown> load_campaign_shown();
void save_campaign_shown(const std::map<std::string, campaign::CampaignShown>& shown);

class MeleeGame;
struct MissionRecord;
struct OrderLog;

bool mission_save_old();

struct MissionStart {
    std::string campaign;
    std::string mission;
    bool campaign_active = false;
    const MissionRecord* saved = nullptr;
};

class MissionMatch {
  public:
    static std::shared_ptr<MissionMatch> open(const casc::Storage& store, const data::Catalog& cat,
                                              const std::string& map_path, const formats::PlacedObjects& objects,
                                              MeleeGame& game, int difficulty = 0,
                                              const MissionStart& start = MissionStart{});

    void on_tick(int tick);
    MissionText text() const;
    void go_live() { ms_->set_bank_writes(true); }
    bool take_save_request();
    bool seal(OrderLog& log, std::string& why) const;
    const campaign::MissionScript& script() const { return *ms_; }
    campaign::MissionScript& script() { return *ms_; }

  private:
    MissionMatch() = default;
    void start_record(const MissionStart& start, int difficulty);
    void wire_pointer(const std::shared_ptr<MissionMatch>& self);
    std::uint32_t hovered_ = sim::kNoTarget;
    MeleeGame* game_ = nullptr;
    formats::PlacedObjects objects_;
    campaign::MissionScriptLoad load_;
    std::unique_ptr<campaign::MissionScript> ms_;
    std::uint64_t camera_seq_ = 0;
    std::uint32_t anim_seq_ = 0;
    void follow_voice();
    void follow_sounds(int script_player, int tick);
    const casc::Storage* store_ = nullptr;
    std::uint64_t scene_seq_ = 0;

  public:
    const std::string& voice_playing() const { return voice_key_; }

  private:
    std::string voice_key_;
    int voice_ = -1;
    std::int64_t alert_seq_ = 0;
    std::int64_t chat_seen_ = 0;
    std::int64_t room_camera_seq_ = 0;
    std::int64_t save_seen_ = 0;
    std::uint32_t color_seq_ = 0;
    std::set<std::int64_t> shown_alerts_;
    void apply_natives(int script_player);
    std::uint64_t selection_seq_ = 0;
    std::uint64_t music_seq_ = ~std::uint64_t(0);
    bool ended_ = false;
    bool vision_applied_ = false;
    bool vision_prev_ = false;
    struct PendingOrder {
        std::uint32_t id = 0;
        std::string ability;
        int cmd = 0;
        std::uint32_t target = 0;
        bool has_point = false;
        double x = 0.0, y = 0.0;
        bool queued = false;
    };
    std::shared_ptr<std::vector<PendingOrder>> pending_orders_ = std::make_shared<std::vector<PendingOrder>>();
};

class MissionOverlay {
  public:
    static std::unique_ptr<MissionOverlay> open(const casc::Storage& store, const data::Catalog& cat,
                                                const std::string& map_path, const std::string& bank_dir = std::string(),
                                                int difficulty = 0);

    void advance_to(std::int64_t tick);
    MissionText text() const;
    std::int64_t tick() const { return tick_; }
    const campaign::MissionScript& script() const { return *ms_; }
    campaign::MissionScript& script() { return *ms_; }
    sim::World& world() { return world_; }

  private:
    MissionOverlay() = default;
    formats::LoadedMap map_;
    sim::World world_;
    campaign::MissionScriptLoad load_;
    std::unique_ptr<campaign::MissionScript> ms_;
    std::int64_t tick_ = 0;
};

}

#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "omc/app/line_voice.hpp"
#include "omc/app/scene_ahead.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/campaign/mission_load.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/scene_trace.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/render/face_pose.hpp"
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
std::string spoken_text(const std::string& s);
MissionText mission_text_of(const campaign::MissionScript& ms, int script_player = 1, bool room = false);
class MeleeGame;
void wire_thinking(campaign::MissionScript& script, MeleeGame& game);
bool mission_match_old();
std::string campaign_bank_dir();
std::string next_mission_path(const std::string& current_map_path, const std::string& next_map);
bool is_story_map(const casc::Storage& store, const std::string& map_path);
void set_campaign_bank_root(const std::string& profile_dir);
campaign::CompletedSet load_campaign_progress(std::string path = std::string());
void save_campaign_progress(const campaign::CompletedSet& done);
void set_campaign_banks_aside();
std::string take_bank_mend();
void mend_campaign_banks();
void mark_mission_replay(bool replay);
void forget_left_replay();
void pay_left_victory();
int saved_campaign_difficulty();

struct CampaignRecord {
    std::string mission;
    int difficulty = 0;
    int seconds = 0;
};
std::vector<CampaignRecord> load_campaign_records();
void add_campaign_record(const std::string& mission, int difficulty, int seconds);
std::string load_campaign_room();
void save_campaign_room(const std::string& map_path);

struct LeftGame {
    std::string save;
    std::string map_path;
};
LeftGame load_left_game();
bool keep_left_game(const LeftGame& left);
void forget_left_game();
void forget_left_game_at(const std::string& save);
std::map<std::string, campaign::CampaignShown> load_campaign_shown(std::string path = std::string());
void save_campaign_shown(const std::map<std::string, campaign::CampaignShown>& shown, std::string path = std::string());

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

struct MissionCopy {
    std::unique_ptr<sim::World> world;
    std::unique_ptr<campaign::MissionScript> script;
};

class MissionMatch {
    friend struct MatchBytes;
  public:
    MissionCopy copy(const sim::World& world) const;
    const campaign::MissionScriptLoad& loaded() const { return load_; }
    static std::shared_ptr<MissionMatch> open(const casc::Storage& store, const data::Catalog& cat,
                                              const std::string& map_path, const formats::PlacedObjects& objects,
                                              MeleeGame& game, int difficulty = 0,
                                              const MissionStart& start = MissionStart{});

    void on_tick(int tick);
    void trace_scene(int player);
    void take_script_selection();
    MissionText text() const;
    void shown_again();
    void go_live() { ms_->set_bank_writes(true); }
    bool victory_left = false;
    bool reward_ahead(int difficulty, campaign::RewardNote& out) const;
    void step_faces();
    void look_ahead(MeleeModels& models, casc::Storage& store) { ahead_.step(models, store); }
    void hold_sounds(bool hold);
    void drop_held_voice();
    bool take_save_request();
    void play_on();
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
    void prepare_faces();
    std::vector<std::string> models_of(const std::string& speaker) const;
    std::vector<render::FaceSpeaker> speakers_of(const std::string& sound, const campaign::SpeakerRef& portrait);
    std::unique_ptr<render::FaceStage> faces_;
    void follow_sounds(int script_player);
    void follow_scene(int tick);
    void hear(int script_player);
    void show_alerts(int script_player);
    bool sounds_held_ = false, voice_held_ = false;
    double face_ms_ = 0.0, face_rest_ms_ = 0.0;
    const casc::Storage* store_ = nullptr;
    std::uint64_t scene_seq_ = 0;
    SceneAhead ahead_;

  public:
    const std::string& voice_playing() const { return line_voice_.key; }

  private:
    LineVoice line_voice_;
    campaign::SceneStateTrace scene_trace_;
    int voice_ = -1;
    std::int64_t alert_seq_ = 0;
    std::int64_t chat_seen_ = 0;
    std::int64_t joins_seen_ = 0;
    std::int64_t room_camera_seq_ = 0;
    std::int64_t save_seen_ = 0;
    std::uint32_t color_seq_ = 0;
    std::set<std::int64_t> shown_alerts_;
    void apply_natives(int script_player);
    std::uint64_t ground_seen_ = ~std::uint64_t(0);
    std::uint64_t selection_seq_ = 0;
    std::uint64_t music_seq_ = ~std::uint64_t(0), ambience_seq_ = ~std::uint64_t(0);
    bool ended_ = false;
    std::uint64_t start_sum_ = 0;
    void take_vision();
    void show(int tick, int script_player);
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

#pragma once

#include <memory>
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
void set_campaign_bank_root(const std::string& profile_dir);
campaign::CompletedSet load_campaign_progress();
void save_campaign_progress(const campaign::CompletedSet& done);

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
    bool seal(OrderLog& log, std::string& why) const;
    const campaign::MissionScript& script() const { return *ms_; }
    campaign::MissionScript& script() { return *ms_; }

  private:
    MissionMatch() = default;
    void start_record(const MissionStart& start, int difficulty);
    MeleeGame* game_ = nullptr;
    formats::PlacedObjects objects_;
    campaign::MissionScriptLoad load_;
    std::unique_ptr<campaign::MissionScript> ms_;
    std::uint64_t camera_seq_ = 0;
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
                                                const std::string& map_path);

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

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "omc/app/mission_text.hpp"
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

class MissionOverlay {
  public:
    static std::unique_ptr<MissionOverlay> open(const casc::Storage& store, const data::Catalog& cat,
                                                const std::string& map_path);

    void advance_to(std::int64_t tick);
    MissionText text() const;
    std::int64_t tick() const { return tick_; }
    const campaign::MissionScript& script() const { return *ms_; }

  private:
    MissionOverlay() = default;
    formats::LoadedMap map_;
    sim::World world_;
    campaign::MissionScriptLoad load_;
    std::unique_ptr<campaign::MissionScript> ms_;
    std::int64_t tick_ = 0;
};

}

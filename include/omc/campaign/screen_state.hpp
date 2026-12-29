#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "omc/campaign/per_player.hpp"
#include "omc/script/state.hpp"

namespace omc::campaign {

struct LoadingLayout {
    std::int32_t image_scale = -1;
    bool placed = false;
    std::int32_t anchor = 0, x = 0, y = 0, w = 0, h = 0;
    std::string restart_help;
    bool empty() const { return image_scale < 0 && !placed && restart_help.empty(); }
};

struct CampaignShown {
    std::string text, image;
    bool finished = false;
};

struct CharacterSheet {
    std::string name, portrait;
};

struct RingFlash {
    std::int64_t period = 0, start_tick = 0;
    bool lit(double tick) const {
        const double gone = tick - double(start_tick);
        const std::int64_t whole = gone > 0.0 ? std::int64_t(gone) : 0;
        return period <= 0 || (whole % period) * 2 < period;
    }
};

struct ScoreCount {
    std::int32_t units_made = 0, units_lost = 0, structures_made = 0, structures_lost = 0;
};

struct ScoreTally {
    PlayerMask counting = 0;
    std::vector<std::uint8_t> seen;
    std::vector<ScoreCount> counts;
};

struct MusicClock {
    std::string soundtrack;
    std::uint64_t plays = 0;
    std::int64_t start_tick = 0;
};

struct HelpTip {
    std::int64_t id = 0;
    PlayerMask players = 0, alerted = 0;
    std::string title, text, alert, icon;
};

struct ScreenState {
    std::vector<HelpTip> tips;
    std::int64_t tips_made = 0;
    LoadingLayout loading;
    PerPlayer<std::map<std::string, CampaignShown>> campaigns;
    std::set<std::string> banks_deleted;
    PerPlayer<CharacterSheet> character;
    std::map<std::uint32_t, RingFlash> ring_flashes;
    ScoreTally score;
    MusicClock music;
    std::map<std::int64_t, PlayerMask> heard_by;

    bool empty() const;
    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
};

}

#pragma once

#include <array>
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
    enum Value { UnitsMade, UnitsLost, StructuresMade, StructuresLost, kValues };
    PlayerMask counting = 0;
    std::array<PlayerMask, kValues> apart{};
    std::vector<std::uint8_t> seen;
    std::vector<ScoreCount> counts;
    PlayerMask counted(Value v) const { return counting ^ apart[v]; }
    bool parted() const { return apart != std::array<PlayerMask, kValues>{}; }
};

struct MusicClock {
    std::string soundtrack;
    std::uint64_t plays = 0;
    std::int64_t start_tick = 0;
};

struct Ambience {
    std::string soundtrack, fallback;
    bool paused = false, fade = false;
    std::int32_t cue = -1, fallback_cue = -1, continuous = -1;
    std::uint64_t seq = 0, plays = 0;

    bool empty() const { return soundtrack.empty() && fallback.empty() && !paused && seq == 0; }
    void play(const std::string& id, int at, bool keep);
    void standard(const std::string& id, int at);
    void stop(bool fades, bool to_standard);
    void hold(bool on, bool fades);
    void unbroken(bool on);
};

struct HelpTip {
    std::int64_t id = 0;
    PlayerMask players = 0, alerted = 0;
    std::string title, text, alert, icon;
};

struct HelpTutorial {
    std::int64_t id = 0;
    PlayerMask players = 0, flashing = 0;
    std::string title, text, icon, film;
};

struct HelpMessage {
    std::int64_t id = 0;
    PlayerMask players = 0;
    std::string speaker, subtitle, model, sound;
};

struct HelpButton {
    PlayerMask named = 0, on = 0;
    void set(PlayerMask players, bool shown) {
        named |= players;
        on = shown ? on | players : on & ~players;
    }
};

struct HelpExtras {
    std::vector<HelpMessage> messages;
    std::map<std::int64_t, PlayerMask> darkens;
    HelpButton tree, glossary;
    std::map<std::string, HelpButton> races;
    bool empty() const { return messages.empty() && darkens.empty() && !tree.named && !glossary.named && races.empty(); }
};

struct SpeakingUnits {
    std::map<std::int64_t, std::uint32_t> sources, lines;
    bool empty() const { return sources.empty() && lines.empty(); }
};

struct SaveBanks {
    bool open = false;
    std::set<std::string> files;
};

struct ScreenState {
    std::vector<HelpTip> tips;
    std::vector<HelpTutorial> tutorials;
    HelpExtras help;
    std::int64_t tips_made = 0;
    std::int64_t help_asked_at = -1;
    PlayerMask help_asked = 0;
    std::int32_t help_page = 0;
    LoadingLayout loading;
    PerPlayer<std::map<std::string, CampaignShown>> campaigns;
    std::set<std::string> banks_deleted;
    SaveBanks save_banks;
    PerPlayer<CharacterSheet> character;
    std::map<std::uint32_t, RingFlash> ring_flashes;
    ScoreTally score;
    MusicClock music;
    std::map<std::int64_t, PlayerMask> heard_by;
    SpeakingUnits speaking;
    Ambience ambience;

    bool empty() const;
    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
};

}

#include "omc/campaign/screen_state.hpp"

#include <tuple>

#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, CampaignShown>) return std::tie(o.text, o.image, o.finished);
    else if constexpr (std::is_same_v<T, HelpTip>) return std::tie(o.id, o.players, o.alerted, o.title, o.text, o.alert, o.icon);
    else if constexpr (std::is_same_v<T, CharacterSheet>) return std::tie(o.name, o.portrait);
    else if constexpr (std::is_same_v<T, ScoreCount>) return std::tie(o.units_made, o.units_lost, o.structures_made, o.structures_lost);
    else if constexpr (std::is_same_v<T, ScoreTally>) return std::tie(o.counting, o.seen, o.counts);
    else if constexpr (std::is_same_v<T, MusicClock>) return std::tie(o.soundtrack, o.plays, o.start_tick);
    else return std::tie(o.image_scale, o.placed, o.anchor, o.x, o.y, o.w, o.h, o.restart_help);
}

bool ScreenState::empty() const {
    return !tips_made && loading.empty() && campaigns.base().empty() && campaigns.own().empty() && banks_deleted.empty() && character.own().empty() && ring_flashes.empty() && score.seen.empty() &&
           !score.counting && music.soundtrack.empty() && !music.plays && heard_by.empty() &&
                     character.base().name.empty() && character.base().portrait.empty();
}

void ScreenState::save(script::StateWriter& w) const {
    StateIo::put(w, loading);
    StateIo::put(w, campaigns);
    w.count(banks_deleted.size());
    for (const std::string& file : banks_deleted) w.text(file);
    StateIo::put(w, character);
    w.count(ring_flashes.size());
    for (const auto& [unit, flash] : ring_flashes) {
        w.u32(unit);
        w.i64(flash.period);
        w.i64(flash.start_tick);
    }
    StateIo::put(w, score);
    StateIo::put(w, music);
    w.count(heard_by.size());
    for (const auto& [id, players] : heard_by) {
        w.i64(id);
        w.u32(players);
    }
    if (!tips_made) return;
    w.i64(tips_made);
    w.count(tips.size());
    for (const HelpTip& tip : tips) StateIo::put(w, tip);
}

bool ScreenState::restore(script::StateReader& r) {
    ScreenState s;
    StateIo::get(r, s.loading);
    StateIo::get(r, s.campaigns);
    std::size_t n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.banks_deleted.insert(r.text());
    StateIo::get(r, s.character);
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        RingFlash& flash = s.ring_flashes[r.u32()];
        flash.period = r.i64();
        flash.start_tick = r.i64();
    }
    StateIo::get(r, s.score);
    if (!s.score.counts.empty() && s.score.counts.size() != std::size_t(kPlayers)) r.reject();
    StateIo::get(r, s.music);
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t id = r.i64();
        s.heard_by[id] = r.u32();
    }
    if (r.ok() && !r.at_end()) {
        s.tips_made = r.i64();
        n = r.count(1);
        for (std::size_t i = 0; i < n && r.ok(); ++i) StateIo::get(r, s.tips.emplace_back());
    }
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}

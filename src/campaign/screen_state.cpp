#include "omc/campaign/screen_state.hpp"

#include <tuple>

#include "omc/campaign/state_io.hpp"
#include "omc/data/audio.hpp"

namespace omc::campaign {

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, CampaignShown>) return std::tie(o.text, o.image, o.finished);
    else if constexpr (std::is_same_v<T, HelpTip>) return std::tie(o.id, o.players, o.alerted, o.title, o.text, o.alert, o.icon);
    else if constexpr (std::is_same_v<T, HelpTutorial>) return std::tie(o.id, o.players, o.flashing, o.title, o.text, o.icon, o.film);
    else if constexpr (std::is_same_v<T, HelpMessage>) return std::tie(o.id, o.players, o.speaker, o.subtitle, o.model, o.sound);
    else if constexpr (std::is_same_v<T, HelpButton>) return std::tie(o.named, o.on);
    else if constexpr (std::is_same_v<T, HelpExtras>) return std::tie(o.messages, o.darkens, o.tree, o.glossary, o.races);
    else if constexpr (std::is_same_v<T, CharacterSheet>) return std::tie(o.name, o.portrait);
    else if constexpr (std::is_same_v<T, ScoreCount>) return std::tie(o.units_made, o.units_lost, o.structures_made, o.structures_lost);
    else if constexpr (std::is_same_v<T, ScoreTally>) return std::tie(o.counting, o.seen, o.counts);
    else if constexpr (std::is_same_v<T, MusicClock>) return std::tie(o.soundtrack, o.plays, o.start_tick);
    else return std::tie(o.image_scale, o.placed, o.anchor, o.x, o.y, o.w, o.h, o.restart_help);
}

bool ScreenState::empty() const {
    return speaking.empty() && !tips_made && help.empty() && loading.empty() && campaigns.base().empty() && campaigns.own().empty() && banks_deleted.empty() && !save_banks.open && character.own().empty() && ring_flashes.empty() && score.seen.empty() &&
           !score.counting && !score.parted() && music.soundtrack.empty() && !music.plays && heard_by.empty() && ambience.empty() &&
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
    const bool bed = !ambience.empty(), banks = save_banks.open || bed, spoken = banks || !speaking.empty(), helped = spoken || !help.empty();
    if (!tips_made && !score.parted() && !helped) return;
    w.i64(tips_made);
    w.count(tips.size());
    for (const HelpTip& tip : tips) StateIo::put(w, tip);
    if (score.parted() || !tutorials.empty() || helped)
        for (const PlayerMask m : score.apart) w.u32(m);
    if (tutorials.empty() && !helped) return;
    w.count(tutorials.size());
    for (const HelpTutorial& t : tutorials) StateIo::put(w, t);
    if (helped) StateIo::put(w, help);
    if (!spoken) return;
    for (const auto* units : {&speaking.sources, &speaking.lines}) {
        w.count(units->size());
        for (const auto& [id, unit] : *units) {
            w.i64(id);
            w.u32(unit);
        }
    }
    if (!banks) return;
    w.count(save_banks.files.size());
    for (const std::string& file : save_banks.files) w.text(file);
    if (!bed) return;
    w.flag(save_banks.open);
    w.text(ambience.soundtrack);
    w.text(ambience.fallback);
    w.flag(ambience.paused);
    w.i32(ambience.cue);
    w.i32(ambience.fallback_cue);
    w.i64(std::int64_t(ambience.seq));
    w.i64(std::int64_t(ambience.plays));
    w.i32(ambience.continuous);
}

void Ambience::play(const std::string& id, int at, bool keep) {
    soundtrack = id;
    cue = at;
    if (keep) standard(id, at);
    paused = false;
    ++plays;
    ++seq;
}

void Ambience::standard(const std::string& id, int at) {
    fallback = id;
    fallback_cue = at;
    if (!soundtrack.empty()) return;
    soundtrack = id;
    cue = at;
    ++seq;
}

void Ambience::stop(bool fades, bool to_standard) {
    soundtrack = to_standard ? fallback : std::string();
    cue = !soundtrack.empty() ? fallback_cue : fades ? -1 : data::kSoundtrackCut;
    ++seq;
}

void Ambience::hold(bool on, bool fades) {
    if (paused == on) return;
    paused = on;
    fade = fades;
    ++seq;
}

void Ambience::unbroken(bool on) {
    if (continuous == std::int32_t(on)) return;
    continuous = on;
    ++seq;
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
    if (r.ok() && !r.at_end())
        for (PlayerMask& m : s.score.apart) m = r.u32();
    if (r.ok() && !r.at_end()) {
        n = r.count(1);
        for (std::size_t i = 0; i < n && r.ok(); ++i) StateIo::get(r, s.tutorials.emplace_back());
    }
    if (r.ok() && !r.at_end()) StateIo::get(r, s.help);
    if (r.ok() && !r.at_end())
        for (auto* units : {&s.speaking.sources, &s.speaking.lines})
            for (std::size_t k = r.count(1); k > 0 && r.ok(); --k) {
                const std::int64_t id = r.i64();
                if (id < 1) r.reject();
                (*units)[id] = r.u32();
            }
    if (r.ok() && !r.at_end()) {
        s.save_banks.open = true;
        n = r.count(1);
        for (std::size_t i = 0; i < n && r.ok(); ++i) s.save_banks.files.insert(r.text());
    }
    if (r.ok() && !r.at_end()) {
        s.save_banks.open = r.flag();
        s.ambience.soundtrack = r.text();
        s.ambience.fallback = r.text();
        s.ambience.paused = r.flag();
        s.ambience.cue = r.i32();
        s.ambience.fallback_cue = r.i32();
        s.ambience.seq = std::uint64_t(r.i64());
        s.ambience.plays = std::uint64_t(r.i64());
    }
    if (r.ok() && !r.at_end()) s.ambience.continuous = r.i32();
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}

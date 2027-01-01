#include "match_internal.hpp"

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/core/install_ids.hpp"

namespace omc::app {

namespace {

constexpr float kPanHalfWidth = 12.0f;
constexpr int kPissedClicks = 4;

bool speech_old() {
    static const bool old = std::getenv("OMC_SPEECH_MIX_OLD") != nullptr;
    return old;
}

bool music_join_old() {
    static const bool old = std::getenv("OMC_MUSIC_JOIN_OLD") != nullptr;
    return old;
}

std::optional<data::UnitEvent> classify_actor_cue(const std::string& name) {
    std::string s;
    s.reserve(name.size());
    for (char c : name) s += (c >= 'A' && c <= 'Z') ? char(c + 32) : c;
    auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
    if (has("death") || has("die")) return data::UnitEvent::Death;
    if (has("attack") || has("fire") || has("launch") || has("weapon") || has("shoot"))
        return data::UnitEvent::Attack;
    if (has("birth") || has("spawn")) return data::UnitEvent::Birth;
    return std::nullopt;
}

float listener_distance(const CameraRig& camera, const sim::Unit& u) {
    const float dx = float(u.x.to_double()) - camera.control.focus.x, dy = float(u.y.to_double()) - camera.control.focus.y;
    return std::sqrt(dx * dx + dy * dy);
}

float listener_pan(const CameraRig& camera, const sim::Unit& u) {
    const render::Vec3 r = camera.control.ground_right();
    const float sx = camera.control.mirror_x ? -1.0f : 1.0f;
    const float dx = float(u.x.to_double()) - camera.control.focus.x, dy = float(u.y.to_double()) - camera.control.focus.y;
    const float p = sx * (dx * r.x + dy * r.y) / kPanHalfWidth;
    return p < -1.0f ? -1.0f : (p > 1.0f ? 1.0f : p);
}

}

void MeleeGame::script_alert(const std::string& alert, const std::string& text, bool has_point, float x, float y, MsgZone zone) {
    float ttl = kScriptMessageSeconds;
    std::string sound;
    if (cat_) {
        if (const auto v = cat_->scalar_num("CAlert", alert, "Life"); v && *v > 0) ttl = float(*v);
        if (const auto v = cat_->scalar("CAlert", alert, "Sound")) sound = *v;
    }
    messages_.emit(zone, text, ttl, has_point, x, y);
    if (!sound.empty()) sound_.play(sound);
}

void MeleeGame::script_alert_clear(const std::string& text, MsgZone zone) {
    auto& all = messages_.mutable_all();
    for (auto it = all.begin(); it != all.end();)
        it = it->zone == zone && it->text == text ? all.erase(it) : std::next(it);
}

bool MeleeGame::jump_to_last_alert() {
    const std::vector<HudMessage>& msgs = messages_.all();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it) {
        if (it->zone != MsgZone::Alert || !it->has_target) continue;
        camera_.control.focus = {it->tx, it->ty, ground_z_at(it->tx, it->ty)};
        camera_.user_scrolled = true;
        return true;
    }
    return false;
}

void MeleeGame::start_race_music() {
    if (!cfg_.mission && !mission_view_.hooks.terrain_ambience.empty()) set_script_music({mission_view_.hooks.terrain_ambience, false, false, -1, 0, true});
    if (!cat_ || cfg_.mission || cfg_.human_player < 0 || sound_.script_music || !sound_.music.soundtrack_id.empty()) return;
    start_music(race_music_id(human_race()));
}

void MeleeGame::ensure_audio() {
    if (sound_.speaker || !ui_store_ || !cat_) return;
    sound_.speaker.reset(new MeleeAudio());
    if (!scene_.actors) build_actor_catalog(*cat_);
    sound_.speaker->bind_catalog(*cat_, *scene_.actors, ui_store_);
    for (const auto& [category, gain] : sound_.levels) sound_.speaker->set_category_gain(category, gain);
    sound_.speaker->start_device();
    scene_.driver.audio = &sound_.cues;
}

void MeleeGame::set_sound_level(const std::string& category, float gain) {
    static const bool old = std::getenv("OMC_MENU_SOUND_OLD") != nullptr;
    if (!old) sound_.levels[category] = gain;
    if (sound_.speaker) sound_.speaker->set_category_gain(category, gain);
}

bool MatchSound::audible(const MatchContext& ctx, const sim::Unit& u) {
    if (ctx.cfg.human_player < 0) return true;
    if (u.player == ctx.cfg.human_player) return true;
    return ctx.world.visible_to(ctx.cfg.human_player, u);
}

void MatchSound::play(const std::string& sound_id) {
    if (speaker) speaker->play_sound(sound_id, 1.0f);
}

void MatchSound::play_alert(const std::string& sound_id) {
    last_alert = sound_id;
    if (speaker) speaker->last_voice_id_ = -1;
    play(sound_id);
    if (speaker && speaker->last_voice_id() >= 0) alert_voice = speaker->last_voice_id();
}

void MatchSound::play_effect(const std::string& sound_id) {
    last_effect = sound_id;
    play(sound_id);
}

void MatchSound::play_error(const std::string& sound_id) {
    last_error = sound_id;
    if (!sound_id.empty() && player_options().errors) play(sound_id);
}

int MatchSound::play_voice(const std::string& key, const std::vector<std::uint8_t>& ogg) {
    if (!speaker || ogg.empty()) return -1;
    if (speech_old()) return speaker->play_bytes(key, ogg, 1.0f, "Voice") ? speaker->last_voice_id() : -1;
    speech = speaker->play_bytes(key, ogg, 1.0f, "Dialogue") ? speaker->last_voice_id() : -1;
    return speech;
}

int MatchSound::play_line(const std::string& sound, const std::vector<MeleeAudio::SoundRead>& reads) {
    if (!speaker || reads.empty()) return -1;
    const int voice = speaker->play_line(sound, reads, 1.0f, speech_old() ? "Voice" : "Dialogue") ? speaker->last_voice_id() : -1;
    if (!speech_old()) speech = voice;
    return voice;
}

void MatchSound::stop_voice(int voice) {
    if (speaker && voice >= 0) speaker->stop_voice(voice);
}

double MatchSound::played_seconds(int voice) const {
    double seconds = -1.0;
    if (speaker && voice >= 0)
        speaker->with_mixer([&](audio::Mixer& mixer) {
            const audio::Voice* v = mixer.is_active(voice) ? mixer.voice(voice) : nullptr;
            if (v && v->src_rate) seconds = v->cursor / double(v->src_rate);
        });
    return seconds;
}

std::string MatchSound::race_music_id(const MatchContext& ctx, int race) {
    if (!ctx.cat) return {};
    const char* tag = race == 1 ? "Prot" : race == 2 ? "Zerg" : "Terr";
    auto gm = ctx.cat->scalar("CRace", tag, "GameMusic");
    if (!gm || gm->empty()) gm = ctx.cat->tag_default_scalar("CRace", "GameMusic");
    if (!gm || gm->empty()) return {};
    std::string id = *gm;
    for (std::size_t p; (p = id.find("##id##")) != std::string::npos;) id.replace(p, 6, tag);
    return id;
}

void MatchSound::drop_track(MusicState& m) {
    if (!speaker) return;
    free_track(m, false, false);
    for (const int voice : {m.voice, m.queued, m.leaving}) speaker->stop_voice(voice);
    m.voice = m.queued = m.leaving = -1;
}

void MatchSound::hold_track(MusicState& m, bool fade) {
    if (!speaker) return;
    for (const int voice : {m.queued, m.leaving}) speaker->stop_voice(voice, fade ? MeleeAudio::kMusicFadeMs : 0, true);
    m.queued = m.leaving = -1;
    m.ahead_known = false;
    m.held = m.playing && speaker->voice_active(m.voice);
    if (!m.held) return;
    speaker->with_mixer([&](audio::Mixer& mixer) {
        mixer.keep(m.voice);
        mixer.stop(m.voice, fade ? MeleeAudio::kMusicFadeMs : 0, true);
    });
}

bool MatchSound::free_track(MusicState& m, bool go_on, bool fade) {
    if (!m.held || !speaker) return false;
    m.held = false;
    speaker->with_mixer([&](audio::Mixer& mixer) {
        if (go_on) mixer.start(m.voice, fade ? MeleeAudio::kMusicFadeMs : 0);
        mixer.release(m.voice);
    });
    return true;
}

void MatchSound::start_track(const MatchContext& ctx, MusicState& m, const std::string& soundtrack_id, int cue) {
    int from = -1;
    free_track(m, false, false);
    MusicState started;
    started.paused = m.paused;
    started.plays = m.plays;
    started.bed = m.bed;
    started.unbroken = m.unbroken;
    if (speaker && !music_join_old()) {
        speaker->stop_voice(m.queued);
        from = m.leaving;
        if (speaker->voice_heard(m.voice)) from = m.voice;
        else speaker->stop_voice(m.voice);
    }
    m = started;
    const data::Soundtrack st = ctx.cat && !soundtrack_id.empty() ? data::resolve_soundtrack(*ctx.cat, soundtrack_id, cue) : data::Soundtrack{};
    if (!st.found || st.master_sound.empty()) {
        if (from >= 0) speaker->stop_voice(from, MeleeAudio::kMusicFadeMs, true);
        return;
    }
    m.leaving = from;
    m.soundtrack_id = soundtrack_id;
    m.cue = cue;
    m.sound_id = st.master_sound;
    m.next = st.next;
    m.delay_min = st.delay_min;
    m.delay_max = st.delay_max;
    m.continuous = st.continuous;
    m.wait_s = 0.0f;
}

void MatchSound::start_victory_music(const MatchContext& ctx, int race) {
    if (ctx.cfg.human_player < 0 || !ctx.cat || script_music) return;
    const std::string victory = std::string(install_ids::kTrackVictoryHead) + (race == 1 ? "Prot" : race == 2 ? "Zerg" : "Terr");
    if (music.soundtrack_id != victory && (music.next.empty() || music.soundtrack_id.rfind(install_ids::kTrackVictoryHead, 0) != 0))
        start_music(ctx, victory);
}

bool MatchSound::set_script_music(const MatchContext& ctx, const ScriptTrack& asked) {
    if (!ctx.cat) return false;
    MusicState& m = asked.bed ? ambience : music;
    m.bed = asked.bed;
    m.unbroken = asked.unbroken;
    if (!asked.bed) script_music = true;
    const bool restart = campaign::native_switch("OMC_MUSIC_PAUSE_RESTART_OLD");
    const bool anew = std::exchange(m.plays, asked.plays) != asked.plays && m.paused && !restart;
    const bool same = asked.soundtrack == m.soundtrack_id && asked.cue == m.cue && !m.soundtrack_id.empty() && !anew;
    if (same && asked.paused == m.paused) return true;
    if (same && !restart) {
        m.paused = asked.paused;
        if (m.paused) hold_track(m, asked.fade);
        else if (!free_track(m, true, asked.fade) && !m.playing) m.wait_s = 0.0f;
        return true;
    }
    const bool cut = asked.soundtrack.empty() && (asked.cue == data::kSoundtrackCut || campaign::native_switch("OMC_MUSIC_STOP_FADE_OLD"));
    if (same || (asked.paused && restart) || cut || music_join_old()) drop_track(m);
    m.paused = asked.paused;
    if (same) {
        m.voice = -1;
        m.playing = false;
        m.wait_s = 0.0f;
        return true;
    }
    start_track(ctx, m, asked.soundtrack, asked.cue);
    return true;
}

float MatchSound::pause_after_piece(const MusicState& m) const {
    if (m.unbroken || (player_options().music_continuous && !m.bed)) return 0.0f;
    const std::uint64_t h = MeleeAudio::play_hash(m.sound_id, std::uint64_t(m.requests));
    const float u = float(h % 10000ull) / 10000.0f;
    return m.delay_min + (m.delay_max - m.delay_min) * u;
}

void MatchSound::look_ahead(const MatchContext& ctx, MusicState& m) {
    if (m.queued != -1 || music_join_old()) return;
    const std::optional<double> left = speaker->voice_left(m.voice);
    if (!left || *left > MeleeAudio::kMusicAheadSeconds) return;
    if (!m.ahead_known) {
        m.ahead_known = true;
        if (!m.next.empty() && !m.continuous) {
            if (ctx.cat) m.ahead = data::resolve_soundtrack(*ctx.cat, m.next).master_sound;
        } else {
            m.ahead = m.sound_id;
            m.ahead_wait = pause_after_piece(m);
        }
    }
    if (m.ahead.empty() || m.ahead_wait > 0.0f || !speaker->prepare(m.ahead)) return;
    MeleeAudio::Join join;
    join.after = m.voice;
    m.queued = speaker->play_music(m.ahead, join);
    if (m.queued < 0) m.queued = -2;
}

void MatchSound::tick_music(const MatchContext& ctx, float dt_s) {
    tick_track(ctx, music, dt_s);
    tick_track(ctx, ambience, dt_s);
}

void MatchSound::tick_track(const MatchContext& ctx, MusicState& m, float dt_s) {
    if (!m.bed && (m.sound_id.empty() || m.paused || (!m.playing && m.wait_s > 0.0f))) MeleeAudio::hand_over_music();
    if (m.sound_id.empty() || m.paused) return;
    if (m.playing) {
        if (!speaker) return;
        if (speaker->voice_active(m.voice)) return look_ahead(ctx, m);
        const int queued = m.queued;
        m.playing = m.ahead_known = false;
        m.voice = m.queued = m.leaving = -1;
        m.ahead.clear();
        m.ahead_wait = 0.0f;
        if (!m.next.empty() && !m.continuous) {
            const std::string nxt = m.next;
            const int req = m.requests;
            const std::string last = m.last_request;
            start_track(ctx, m, nxt, -1);
            m.requests = req;
            m.last_request = last;
            if (m.sound_id.empty()) return;
        } else {
            m.wait_s = pause_after_piece(m);
        }
        if (queued >= 0 && speaker->voice_active(queued)) {
            ++m.requests;
            m.last_request = m.sound_id;
            m.voice = queued;
            m.playing = true;
            return;
        }
    }
    if (m.wait_s > 0.0f) {
        m.wait_s -= dt_s;
        return;
    }
    if (!m.asked) {
        m.asked = true;
        ++m.requests;
        m.last_request = m.sound_id;
    }
    if (speaker && !speaker->prepare(m.sound_id)) return;
    m.asked = false;
    m.playing = true;
    if (speaker) {
        MeleeAudio::Join join;
        if (speaker->voice_active(m.leaving)) {
            join.over = m.leaving;
            join.over_ms = join.fade_in_ms = MeleeAudio::kMusicFadeMs;
        }
        if (!m.bed) join.fade_in_ms = std::max(join.fade_in_ms, MeleeAudio::hand_over_music());
        m.voice = speaker->play_music(m.sound_id, join);
        if (m.voice < 0) {
            speaker->stop_voice(m.leaving, MeleeAudio::kMusicFadeMs, true);
            m.leaving = -1;
            m.playing = false;
            m.wait_s = 60.0f;
        }
    }
}

void MatchSound::mix(bool victory) {
    if (!speaker) return;
    using State = MeleeAudio::MixState;
    const State want = victory ? (script_music && !campaign::native_switch("OMC_WON_MIX_OLD") ? State::Won : State::Victory) : speaker->voice_active(speech) ? State::Speech : State::Game;
    if (speaker->mix_state() != want) speaker->apply_mix_state(want, speech_old() || want == State::Won ? 0 : MeleeAudio::kMixFadeMs);
    speaker->set_most_voices(player_options().channels);
    if (alert_voice >= 0 && !speaker->voice_active(alert_voice)) alert_voice = -1;
    if (alert_voice >= 0) speaker->hold_down_others(speaker->category_of(last_alert), player_options().alert_fade, MeleeAudio::kMixFadeMs);
    else speaker->hold_down_others({}, 1.0f, MeleeAudio::kMixFadeMs);
}

std::string MatchSound::error_sound_id(const MatchContext& ctx, int race, sim::CmdError e) {
    if (!ctx.cat) return {};
    const char* base = nullptr;
    switch (e) {
        case sim::CmdError::NotEnoughMinerals: base = "NeedMoreMinerals"; break;
        case sim::CmdError::NotEnoughVespene: base = "NeedMoreGas"; break;
        case sim::CmdError::NotEnoughFood: base = "NeedMoreFood"; break;
        case sim::CmdError::CantBuildOnThat: base = "PlaceOnVespeneGeyser"; break;
        case sim::CmdError::CantBuildLocationBlocked:
        case sim::CmdError::CantBuildTooCloseToResources:
        case sim::CmdError::CantBuildTooFarFromCreepSource:
        case sim::CmdError::CantBuildTooCloseToCreepSource:
        case sim::CmdError::CantBuildTooFarFromBuildPowerSource:
        case sim::CmdError::TechRequirementsNotMet: base = "BuildError"; break;
        case sim::CmdError::NotEnoughEnergy: base = "NotEnoughEnergy"; break;
        case sim::CmdError::MustBuildRefineryFirst:
        case sim::CmdError::TargetIsTooClose:
        case sim::CmdError::Cooldown:
        case sim::CmdError::None:
        default: break;
    }
    if (!base) return {};
    const std::string id = std::string(install_ids::kSoundAlertHead) + (race == 1 ? "Protoss" : race == 2 ? "Zerg" : "Terran") + base;
    return ctx.cat->find("CSound", id) ? id : std::string();
}

std::string MatchSound::alert_sound_id(const MatchContext& ctx, int race, AlertKind kind, const std::string& alert_override) {
    if (!ctx.cat) return {};
    const char* base = nullptr;
    switch (kind) {
        case AlertKind::AttackUnit: base = "AttackUnit"; break;
        case AlertKind::AttackTown: base = "AttackTown"; break;
        case AlertKind::UpgradeComplete: base = "UpgradeComplete"; break;
        case AlertKind::BuildComplete: base = "BuildComplete"; break;
        case AlertKind::ResourceExhausted:
            base = alert_override.empty() ? "ResourceExhausted_Mineral" : alert_override.c_str();
            break;
    }
    if (!base) return {};
    const char* suffix = race == 1 ? "_Prot" : race == 2 ? "_Zerg" : "_Terr";
    if (auto s = ctx.cat->scalar("CAlert", std::string(base) + suffix, "Sound"))
        if (!s->empty()) return *s;
    return {};
}

void MatchSound::observe_units(const MatchContext& ctx, const CameraRig& camera, std::vector<std::uint32_t>& played) {
    const std::vector<Unit>& units = ctx.world.units();
    const std::size_t n = units.size();
    if (unit_known.size() < n) {
        unit_known.resize(n, 0);
        unit_alive.resize(n, 0);
        unit_cooldown.resize(n);
    }
    const sim::Fixed zero = sim::Fixed::from_int(0);
    auto mark = [&](std::size_t id, data::UnitEvent ev) {
        played.push_back((std::uint32_t(id) << 2) | std::uint32_t(ev));
    };
    for (std::size_t i = 0; i < n; ++i) {
        const Unit& u = units[i];
        const bool heard = audible(ctx, u);
        if (!unit_known[i]) {
            unit_known[i] = 1;
            if (heard && units_seeded && u.player >= 0 && !u.catalog_id.empty())
                if (speaker->play_event(u.catalog_id, data::UnitEvent::Ready, 1.0f, listener_distance(camera, u), listener_pan(camera, u)))
                    mark(i, data::UnitEvent::Ready);
            unit_alive[i] = u.alive ? 1 : 0;
            unit_cooldown[i] = u.cooldown;
            continue;
        }
        if (heard && unit_alive[i] && !u.alive && !u.catalog_id.empty())
            if (speaker->play_event(u.catalog_id, data::UnitEvent::Death, 1.0f, listener_distance(camera, u), listener_pan(camera, u)))
                mark(i, data::UnitEvent::Death);
        if (heard && u.alive && u.cooldown > unit_cooldown[i] && unit_cooldown[i] == zero && !u.catalog_id.empty())
            if (speaker->play_event(u.catalog_id, data::UnitEvent::Attack, kCombatCueTrim, listener_distance(camera, u), listener_pan(camera, u)))
                mark(i, data::UnitEvent::Attack);
        unit_alive[i] = u.alive ? 1 : 0;
        unit_cooldown[i] = u.cooldown;
    }
    units_seeded = true;
}

void MatchSound::play_unit_events(const MatchContext& ctx, const CameraRig& camera, bool ticked, bool in_room) {
    if (!speaker) return;
    std::vector<std::uint32_t> played;
    if (ticked) observe_units(ctx, camera, played);
    for (const render::AudioSink::Cue& cue : cues.drain()) {
        if (cue.unit < ctx.world.units().size() && ctx.cat) {
            const Unit& at = ctx.world.units()[cue.unit];
            if (play_event_data(*ctx.cat, at.catalog_id, cue.name, cue.data, in_room ? -1.0f : listener_distance(camera, at),
                                in_room ? 0.0f : listener_pan(camera, at)))
                continue;
        }
        std::optional<data::UnitEvent> ev = classify_actor_cue(cue.name);
        if (!ev || cue.unit >= ctx.world.units().size()) continue;
        const Unit& cu = ctx.world.units()[cue.unit];
        if (cu.catalog_id.empty()) continue;
        const std::uint32_t key = (cue.unit << 2) | std::uint32_t(*ev);
        if (std::find(played.begin(), played.end(), key) != played.end()) continue;
        keep_event_voice(speaker->play_event(cu.catalog_id, *ev, kCombatCueTrim, listener_distance(camera, cu)) > 0);
    }
}

void MatchSound::play_order(const MatchContext& ctx, const CameraRig& camera, std::uint32_t unit_id, data::UnitEvent ev, float gain) {
    if (!speaker || !player_options().responses || unit_id == sim::kNoTarget || unit_id >= ctx.world.units().size()) return;
    const Unit& u = ctx.world.units()[unit_id];
    if (!u.alive || u.player != ctx.cfg.human_player || u.catalog_id.empty()) return;
    speaker->play_event(u.catalog_id, ev, gain, listener_distance(camera, u), listener_pan(camera, u));
}

void MatchSound::play_selection(const MatchContext& ctx, const CameraRig& camera, std::uint32_t lead, bool clicked) {
    if (lead != select_lead) {
        if (lead != sim::kNoTarget) play_order(ctx, camera, lead, data::UnitEvent::Select, 1.0f);
        select_lead = lead;
        select_repeat = 0;
    } else if (clicked && lead != sim::kNoTarget && ctx.selection.size() == 1) {
        if (++select_repeat >= kPissedClicks) {
            play_order(ctx, camera, lead, data::UnitEvent::Pissed, 1.0f);
            select_repeat = 0;
        }
    }
}

}

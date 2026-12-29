#include "match_internal.hpp"

namespace omc::app {

namespace {

constexpr float kPanHalfWidth = 12.0f;
constexpr int kPissedClicks = 4;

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

void MeleeGame::script_alert(const std::string& alert, const std::string& text, bool has_point, float x, float y) {
    float ttl = 5.0f;
    std::string sound;
    if (cat_) {
        if (const auto v = cat_->scalar_num("CAlert", alert, "Life"); v && *v > 0) ttl = float(*v);
        if (const auto v = cat_->scalar("CAlert", alert, "Sound")) sound = *v;
    }
    messages_.emit(MsgZone::Alert, text, ttl, has_point, x, y);
    if (!sound.empty()) sound_.play(sound);
}

void MeleeGame::script_alert_clear(const std::string& text) {
    auto& all = messages_.mutable_all();
    for (auto it = all.begin(); it != all.end();)
        it = it->zone == MsgZone::Alert && it->text == text ? all.erase(it) : std::next(it);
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
    if (!cat_ || cfg_.mission || cfg_.human_player < 0 || sound_.script_music || !sound_.music.soundtrack_id.empty()) return;
    start_music(race_music_id(human_race()));
}

void MeleeGame::ensure_audio() {
    if (sound_.speaker || !ui_store_ || !cat_) return;
    sound_.speaker.reset(new MeleeAudio());
    if (!scene_.actors) build_actor_catalog(*cat_);
    sound_.speaker->bind_catalog(*cat_, *scene_.actors, ui_store_);
    sound_.speaker->start_device();
    scene_.driver.audio = &sound_.cues;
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
    play(sound_id);
}

void MatchSound::play_effect(const std::string& sound_id) {
    last_effect = sound_id;
    play(sound_id);
}

void MatchSound::play_error(const std::string& sound_id) {
    last_error = sound_id;
    if (!sound_id.empty()) play(sound_id);
}

int MatchSound::play_voice(const std::string& key, const std::vector<std::uint8_t>& ogg) {
    if (!speaker || ogg.empty()) return -1;
    try {
        audio::VorbisPcm p = audio::decode_ogg_vorbis(ogg);
        audio::PcmClip clip;
        clip.samples = std::move(p.interleaved);
        clip.rate = p.rate;
        clip.channels = p.channels;
        if (!speaker->play_clip(key, clip, 1.0f, 1.0, "Voice")) return -1;
    } catch (const std::exception&) {
        return -1;
    }
    return speaker->last_voice_id();
}

void MatchSound::stop_voice(int voice) {
    if (speaker && voice >= 0) speaker->stop_voice(voice);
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

void MatchSound::start_music(const MatchContext& ctx, const std::string& soundtrack_id) {
    music = MusicState{};
    if (!ctx.cat || soundtrack_id.empty()) return;
    const data::Soundtrack st = data::resolve_soundtrack(*ctx.cat, soundtrack_id);
    if (!st.found || st.master_sound.empty()) return;
    music.soundtrack_id = soundtrack_id;
    music.sound_id = st.master_sound;
    music.next = st.next;
    music.delay_min = st.delay_min;
    music.delay_max = st.delay_max;
    music.continuous = st.continuous;
    music.wait_s = 0.0f;
}

void MatchSound::start_victory_music(const MatchContext& ctx, int race) {
    if (ctx.cfg.human_player < 0 || !ctx.cat || script_music) return;
    const std::string victory = std::string("MusicVictory_") + (race == 1 ? "Prot" : race == 2 ? "Zerg" : "Terr");
    if (music.soundtrack_id != victory && (music.next.empty() || music.soundtrack_id.rfind("MusicVictory_", 0) != 0))
        start_music(ctx, victory);
}

bool MatchSound::set_script_music(const MatchContext& ctx, const std::string& soundtrack_id, bool paused) {
    if (!ctx.cat) return false;
    script_music = true;
    const bool same = soundtrack_id == music.soundtrack_id && !music.soundtrack_id.empty();
    if (same && paused == music_paused) return true;
    if (speaker && music.voice >= 0) speaker->stop_voice(music.voice);
    music_paused = paused;
    if (same) {
        music.voice = -1;
        music.playing = false;
        music.wait_s = 0.0f;
        return true;
    }
    start_music(ctx, soundtrack_id);
    return true;
}

void MatchSound::tick_music(const MatchContext& ctx, float dt_s) {
    if (music.sound_id.empty() || music_paused) return;
    if (music.playing) {
        if (!speaker || speaker->voice_active(music.voice)) return;
        music.playing = false;
        music.voice = -1;
        if (!music.next.empty() && !music.continuous) {
            const std::string nxt = music.next;
            const int req = music.requests;
            const std::string last = music.last_request;
            start_music(ctx, nxt);
            music.requests = req;
            music.last_request = last;
            if (music.sound_id.empty()) return;
        } else {
            const std::uint64_t h = MeleeAudio::play_hash(music.sound_id, std::uint64_t(music.requests));
            const float u = float(h % 10000ull) / 10000.0f;
            music.wait_s = music.delay_min + (music.delay_max - music.delay_min) * u;
        }
    }
    if (music.wait_s > 0.0f) {
        music.wait_s -= dt_s;
        return;
    }
    ++music.requests;
    music.last_request = music.sound_id;
    music.playing = true;
    if (speaker) {
        speaker->play_sound(music.sound_id, 1.0f);
        music.voice = speaker->last_voice_id();
        if (music.voice < 0) music.playing = false;
    }
}

void MatchSound::mix(bool victory) {
    if (!speaker) return;
    const MeleeAudio::MixState want = victory ? MeleeAudio::MixState::Victory : MeleeAudio::MixState::Game;
    if (speaker->mix_state() != want) speaker->apply_mix_state(want);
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
        case sim::CmdError::None: break;
    }
    if (!base) return {};
    const std::string id = std::string("Alert_") + (race == 1 ? "Protoss" : race == 2 ? "Zerg" : "Terran") + base;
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

void MatchSound::play_unit_events(const MatchContext& ctx, const CameraRig& camera, bool ticked) {
    if (!speaker) return;
    std::vector<std::uint32_t> played;
    if (ticked) observe_units(ctx, camera, played);
    for (const render::AudioSink::Cue& cue : cues.drain()) {
        std::optional<data::UnitEvent> ev = classify_actor_cue(cue.name);
        if (!ev || cue.unit >= ctx.world.units().size()) continue;
        const Unit& cu = ctx.world.units()[cue.unit];
        if (cu.catalog_id.empty()) continue;
        const std::uint32_t key = (cue.unit << 2) | std::uint32_t(*ev);
        if (std::find(played.begin(), played.end(), key) != played.end()) continue;
        speaker->play_event(cu.catalog_id, *ev, kCombatCueTrim, listener_distance(camera, cu));
    }
}

void MatchSound::play_order(const MatchContext& ctx, const CameraRig& camera, std::uint32_t unit_id, data::UnitEvent ev, float gain) {
    if (!speaker || unit_id == sim::kNoTarget || unit_id >= ctx.world.units().size()) return;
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

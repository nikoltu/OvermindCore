#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

#include "omc/app/melee_game.hpp"

namespace omc::app {

struct MeleeGame::ReplayState {
    explicit ReplayState(const sim::World& w) : world(w) {}
    sim::World world;
    std::optional<CastPolicy> casts;
    Match::Kept match;
    std::vector<std::array<ai::BuildItem, 4>> protos;
    StatRecorder statistics;
    sim::ScoreKeeper score;
    AlertWatcher alerts{0};
    MatchLog log;
    OrderRules::Saved rules;
    std::vector<sim::VisionGrid> seen;
    std::vector<ReplayFog> fog;
    MusicState music;
    bool script_music = false;
    std::size_t cursor = 0, speeds = 0;
    bool exact = false;
};

namespace {

std::size_t state_bytes(const sim::World& w, std::size_t seen_cells) {
    constexpr std::size_t kUnitHeap = 1200, kCellBytes = 24;
    const std::size_t cells = std::size_t(w.nav().width()) * std::size_t(w.nav().height()) +
                              std::size_t(w.creep().grid().width()) * std::size_t(w.creep().grid().height());
    return sizeof(sim::World) + (std::size_t(4) << 10) * 64 + w.units().size() * (sizeof(sim::Unit) + kUnitHeap) + cells * kCellBytes + seen_cells;
}

}

bool MeleeGame::replay_seek_old() {
    static const bool old = std::getenv("OMC_REPLAY_SEEK_OLD") != nullptr;
    return old;
}

bool score_by_frame() {
    static const bool old = std::getenv("OMC_SCORE_FRAME_OLD") != nullptr;
    return old;
}

void MeleeGame::observe_score() {
    score_.observe(world_, [](const sim::Unit& u) { return u.player >= 0 && u.speed.raw() == 0; });
}

void MeleeGame::start_replay_control() {
    replay_.seat = replay_.view = cfg_.human_player;
    replay_.base_units = world_.units().size();
    replay_.seen.clear();
    replay_.fog.clear();
    replay_.creep_index.clear();
    sound_.jump_voice = -1;
    replay_.seek_target = replay_.reload = -1;
    const bool keeps = !replay_seek_old() && !mission_view_.tick_hook && !cfg_.mission;
    replay_.states.configure(ReplayStates::kIntervalSeconds * sim::World::kTicksPerSecond, keeps ? ReplayStates::default_limit() : 0);
}

void MeleeGame::replay_tick() {
    ReplaySeat seat(*this);
    feed_replay(ReplayPhase::Input);
    ctx_.match.tick(rules_);
}

void MeleeGame::replay_look() {
    const int p = world_.tick() % sim::World::kTicksPerSecond;
    if (p < 16) replay_look_at(p);
}

int MeleeGame::result_seat() const {
    static const bool old = std::getenv("OMC_REPLAY_RESULT_SEAT_OLD") != nullptr;
    return replay_drive_ && !replay_seek_old() && !old ? replay_.seat : cfg_.human_player;
}

static bool replay_sound_old() {
    static const bool old = std::getenv("OMC_REPLAY_SOUND_OLD") != nullptr;
    return old;
}

void MeleeGame::begin_jump_sound() {
    if (replay_.seek_target >= 0 || replay_sound_old()) return;
    sound_.jump_voice = sound_.music.voice;
    sound_.jump_track = sound_.music.soundtrack_id;
    if (sound_.speaker) sound_.speaker->stop_all_but(sound_.jump_voice);
}

void MeleeGame::end_jump_sound() {
    if (replay_sound_old()) return;
    if (sound_.speaker && sound_.jump_voice >= 0) {
        if (!sound_.music.paused && sound_.music.soundtrack_id == sound_.jump_track && sound_.speaker->voice_active(sound_.jump_voice)) {
            sound_.music.voice = sound_.jump_voice;
            sound_.music.playing = true;
        } else {
            sound_.speaker->stop_voice(sound_.jump_voice);
        }
    }
    sound_.jump_voice = -1;
}

void MeleeGame::keep_replay_state() {
    const int tick = world_.tick();
    if (!replay_drive_ || !replay_.states.wants(tick)) return;
    const std::uint64_t hash = ctx_.match.state_hash();
    if (const ReplayStates::Entry* e = replay_.states.at(tick)) {
        if (e->hash == hash) return;
        std::fprintf(stderr, "replay: the state at tick %d differs after a jump\n", tick);
        replay_.states.configure(1, 0);
        replay_.reload = replay_.seek_target >= 0 ? replay_.seek_target : tick;
        return;
    }
    auto s = std::make_shared<ReplayState>(world_);
    if (cast_policy_) s->casts.emplace(*cast_policy_);
    s->match = ctx_.match.keep();
    for (const std::unique_ptr<ai::MeleeAI>& a : ctx_.match.ais()) {
        const ai::MeleeConfig& c = a->config();
        s->protos.push_back({c.army_unit, c.worker_unit, c.producer_unit, c.supply_unit});
    }
    s->statistics = replay_.statistics;
    s->score = score_;
    s->alerts = sound_.alerts;
    s->log = match_log_;
    s->rules = order_rules_.kept;
    s->seen = replay_.seen;
    s->fog = replay_.fog;
    s->music = sound_.music;
    s->script_music = sound_.script_music;
    s->cursor = replay_.cursor;
    s->speeds = replay_.speeds;
    s->exact = replay_.exact_now;
    std::size_t cells = 0;
    for (const sim::VisionGrid& v : replay_.seen) cells += std::size_t(v.width()) * std::size_t(v.height()) * sizeof(sim::Visibility);
    for (const ReplayFog& f : replay_.fog) cells += f.bytes();
    replay_.states.add({tick, state_bytes(world_, cells), hash, std::move(s)});
}

void MeleeGame::restore_replay_state(const ReplayState& s) {
    world_ = s.world;
    if (cast_policy_ && s.casts) *cast_policy_ = *s.casts;
    ctx_.match.restore(s.match);
    for (std::size_t i = 0; i < s.protos.size() && i < ctx_.match.ais().size(); ++i) {
        ai::MeleeConfig& c = ctx_.match.ais()[i]->config();
        c.army_unit = s.protos[i][0];
        c.worker_unit = s.protos[i][1];
        c.producer_unit = s.protos[i][2];
        c.supply_unit = s.protos[i][3];
    }
    replay_.statistics = s.statistics;
    score_ = s.score;
    sound_.alerts = s.alerts;
    sound_.alerts.set_player(std::max(0, replay_.view));
    match_log_ = s.log;
    order_rules_.kept = s.rules;
    replay_.seen = s.seen;
    replay_.fog = s.fog;
    if (!replay_sound_old()) {
        const bool other = sound_.music.soundtrack_id != s.music.soundtrack_id;
        if (other) sound_.music = s.music;
        sound_.music.paused = s.music.paused;
        sound_.script_music = s.script_music;
        if (other) {
            sound_.music.voice = -1;
            sound_.music.playing = false;
            sound_.music.wait_s = 0.0f;
        }
    }
    replay_.cursor = s.cursor;
    replay_.speeds = s.speeds;
    replay_.exact_now = s.exact;
    replay_.finished = replay_.diverged = false;
    outcome_ = MatchResult::Outcome::Ongoing;
    surrendered_player_ = -1;
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(), [this](std::uint32_t id) { return id >= world_.units().size(); }), selection_.end());
    groups_ = ControlGroups{};
    camera_.follow.stop();
    messages_.mutable_all().clear();
    snapshot_positions(scene_.curr_pos);
    scene_.prev_pos = scene_.curr_pos;
}

bool MeleeGame::replay_seek(int tick) {
    if (!replay_drive_ || replay_seek_old()) return false;
    tick = std::clamp(tick, 0, replay_.total);
    const ReplayStates::Entry* e = replay_.states.before(tick);
    const int now = world_.tick();
    if (tick < now && !e) {
        replay_.seek_target = -1;
        replay_.reload = tick;
        return false;
    }
    begin_jump_sound();
    if (e && (tick < now || e->tick > now)) restore_replay_state(*static_cast<const ReplayState*>(e->state.get()));
    replay_.seek_from = world_.tick();
    replay_.seek_target = tick;
    return true;
}

float MeleeGame::replay_seek_progress() const {
    if (replay_.seek_target < 0 || replay_.seek_target <= replay_.seek_from) return 1.0f;
    return std::clamp(float(world_.tick() - replay_.seek_from) / float(replay_.seek_target - replay_.seek_from), 0.0f, 1.0f);
}

bool MeleeGame::run_replay_seek(double budget_ms) {
    const auto begin = std::chrono::steady_clock::now();
    std::unique_ptr<MeleeAudio> quiet = std::move(sound_.speaker);
    const GameClock::Speed speed = ctx_.clock.speed();
    bool done = world_.tick() >= replay_.seek_target;
    while (!done && replay_.reload < 0) {
        keep_replay_state();
        replay_tick();
        message_log_forward();
        if (score_by_frame()) observe_score();
        replay_look();
        world_.take_hit_events();
        world_.take_launch_events();
        order_rules_.train_events.clear();
        done = world_.tick() >= replay_.seek_target;
        if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() >= budget_ms) break;
    }
    ctx_.clock.set_speed(speed);
    sound_.speaker = std::move(quiet);
    if (!done) return false;
    end_jump_sound();
    replay_.seek_target = -1;
    replay_look_at(replay_.view);
    if (world_.tick() >= replay_.total) finish_replay();
    accum_ms_ = 0.0f;
    start_view_over();
    return true;
}

void MeleeGame::start_view_over() {
    const std::size_t n = world_.units().size();
    world_.clear_last_error();
    messages_.mutable_all().clear();
    snapshot_positions(scene_.curr_pos);
    scene_.prev_pos = scene_.curr_pos;
    scene_.driver.shadows.clear();
    scene_.driver.actors.clear();
    scene_.driver.placed.assign(n, 1);
    for (std::size_t p = 0; p < layout_.players.size(); ++p) {
        const std::size_t done = sim::RuleAccess::upgrade_level(world_, int(p));
        scene_.driver.upgrades_seen[int(p)] = done;
        if (p < scene_.upg_seen.size()) scene_.upg_seen[p] = done;
    }
    const std::size_t base = std::min(n, replay_.base_units);
    scene_.bound_count = std::min(scene_.bound_count, base);
    scene_.bound_cat.resize(std::min(scene_.bound_cat.size(), base));
    scene_.bound_building.resize(std::min(scene_.bound_building.size(), base));
    scene_.corpses.clear();
    scene_.death_splats.clear();
    scene_.fx_decals.clear();
    scene_.impacts.clear();
    scene_.effect_doodads.clear();
    scene_.beams.clear();
    scene_.burning.clear();
    scene_.shots_seen.clear();
    scene_.spent_fx.clear();
    scene_.nova_prev.clear();
    hud_.flash_hp.clear();
    flash_ms_.clear();
    scene_.halluc_since_ms.clear();
    scene_.blob_born_ms.clear();
    scene_.zone_marker.clear();
    status_trail_tick_ = -1;
    scene_.splat_quads.clear();
    scene_.splat_none.clear();
    scene_.power_quads.clear();
    scene_.power_quad_none.clear();
    scene_.power_quad_at.clear();
    sound_.unit_known.clear();
    sound_.unit_alive.clear();
    sound_.unit_cooldown.clear();
    sound_.units_seeded = false;
    sound_.cues.drain();
    order_rules_.train_events.clear();
    scene_.constructing_seen.clear();
    scene_.death_seen.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) scene_.death_seen[i] = world_.units()[i].alive ? 0 : 1;
    pointer_.hover_unit = 0xFFFFFFFFu;
    scene_.fx_host.start_over(world_);
    set_replay_view(replay_.view);
}

void MeleeGame::set_replay_view(int player) {
    if (!replay_drive_ || replay_seek_old()) return;
    if (player < 0 || std::size_t(player) >= layout_.players.size()) player = -1;
    if (player != replay_.view) {
        if (replay_.seek_target < 0) replay_look_at(player);
        selection_.clear();
        messages_.mutable_all().clear();
    }
    replay_.view = cfg_.human_player = player;
    sound_.alerts.set_player(std::max(0, player));
    fog_view_.vision = player >= 0 && std::size_t(player) < replay_.seen.size() ? replay_.seen[std::size_t(player)] : sim::VisionGrid{};
    fog_view_.snapshots.clear();
    fog_view_.seen.clear();
    fog_view_.blend.clear();
    fog_view_.creep_seen = sim::CreepGrid{};
    fog_view_.creep_vis_index.clear();
    show_replay_fog(player);
    card_cache_ = CardCache{};
    order_rules_.gate_tech = GateTech{};
    armed_.card_page = 0;
}

}

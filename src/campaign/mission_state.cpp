#include <algorithm>
#include <tuple>
#include <type_traits>

#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/campaign/state_io.hpp"
#include "omc/core/field_count.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::StateReader;
using script::StateWriter;

namespace {

template <typename T, template <typename...> class C>
struct is_a : std::false_type {};
template <template <typename...> class C, typename... A>
struct is_a<C<A...>, C> : std::true_type {};

void put_int(StateWriter& w, std::int64_t v) {
    std::uint64_t z = (std::uint64_t(v) << 1) ^ (v < 0 ? ~std::uint64_t(0) : 0);
    while (z >= 0x80) {
        w.u8(std::uint8_t(z | 0x80));
        z >>= 7;
    }
    w.u8(std::uint8_t(z));
}

std::int64_t get_int(StateReader& r) {
    std::uint64_t z = 0;
    for (int shift = 0;; shift += 7) {
        const std::uint8_t b = r.u8();
        if (shift == 63 && b > 1) {
            r.reject();
            return 0;
        }
        z |= std::uint64_t(b & 0x7f) << shift;
        if (!(b & 0x80)) break;
    }
    return std::int64_t(z >> 1) ^ -std::int64_t(z & 1);
}

void put_part(StateWriter& w, script::StateKind kind, const script::ProgramHash& program, const StateWriter& part) {
    const std::vector<std::uint8_t> bytes = part.finish(kind, program);
    w.count(bytes.size());
    for (const std::uint8_t b : bytes) w.u8(b);
}

std::string damaged_part(script::StateKind kind) {
    static const char* const kNames[] = {"", "machine", "runtime", "values of the mission", "dialogs", "talks", "text tags", "portraits", "scene animation", "natives", "conversation nodes", "star map",
                                         "next difficulty", "saved banks", "sounds", "room camera", "animations of types", "windows of the ship", "hub", "mission data", "rooms", "waves", "ground",
                                         "rebuilding", "towns", "ending", "screen", "settings of the computer player", "award counts", "rest"};
    return kNames[std::size_t(kind)];
}

bool open_part(StateReader& r, script::StateKind kind, const script::ProgramHash& program, std::vector<std::uint8_t>& bytes, StateReader& part) {
    bytes.clear();
    r.enter(kind);
    const std::size_t n = r.count(1);
    for (std::size_t k = 0; k < n && r.ok(); ++k) bytes.push_back(r.u8());
    std::string why;
    if (r.ok() && part.open(bytes, kind, program, why)) return true;
    r.reject();
    return false;
}

}

struct MissionScript::StateAccess {
    static auto fields(HandicapSeen& o) { return std::tie(o.init, o.type_id, o.base_hp, o.base_sh, o.set_hp, o.set_sh); }
    static auto fields(Autocast& o) {
        return std::tie(o.ability, o.range, o.req_attr, o.exc_attr, o.req_plane, o.exc_plane, o.visible, o.not_types);
    }
    static auto fields(CameraRequest& o) { return std::tie(o.x, o.y, o.seq, o.values, o.model_unit, o.model_camera); }
    static auto fields(IdleWait& o) { return std::tie(o.thread, o.units, o.need); }
    static auto fields(PlayedSound& o) { return std::tie(o.start_tick, o.length); }
    static auto fields(GroupLoop& o) { return std::tie(o.units, o.at, o.depth, o.fn); }
    static auto fields(BankStoreValue& o) { return std::tie(o.type, o.i, o.s, o.x, o.y); }
    static auto fields(BankStore& o) { return std::tie(o.name, o.player, o.exists, o.sections); }
    static auto fields(SpeakerRef& o) { return std::tie(o.unit, o.model, o.animation); }
    static auto fields(Transmission& o) { return std::tie(o.end_tick, o.start_tick, o.speaker, o.text, o.portrait, o.sound); }
    static auto fields(MissionPing& o) {
        return std::tie(o.model, o.players, o.x, o.y, o.unit, o.scale, o.r, o.g, o.b, o.visible, o.end_tick);
    }
    static auto fields(MissionPings& o) { return std::tie(o.items_, o.last_); }
    static auto fields(Objective& o) { return std::tie(o.name, o.description, o.state, o.primary, o.shown, o.destroyed); }
    static auto fields(VictoryPanel& o) {
        return std::tie(o.shown, o.credits, o.text, o.stats, o.tracked, o.tracked_at, o.achievements, o.awarded);
    }
    static auto fields(Transition& o) {
        return std::tie(o.next_map, o.loading_image, o.loading_title, o.loading_subtitle, o.loading_body, o.loading_help);
    }
    static auto fields(Presentation& o) {
        return std::tie(o.cinematic, o.ui_mode, o.ui_mode_from, o.mode_start, o.mode_end, o.fade_from, o.fade_to,
                        o.fade_start, o.fade_end, o.fade_r, o.fade_g, o.fade_b, o.world_visible, o.cursor_visible);
    }
    static auto fields(Music& o) {
        return std::tie(o.soundtrack, o.fallback, o.paused, o.continuous, o.seq, o.plays, o.stops, o.cue, o.fallback_cue);
    }
    static auto fields(WorldStats& o) {
        return std::tie(o.units_from_data, o.orders_issued, o.orders_unmapped, o.ability_orders, o.ability_orders_refused,
                        o.orders_not_carried, o.actor_calls, o.actor_messages_applied, o.actor_messages_dropped,
                        o.point_models_created, o.point_messages_sent, o.doodad_messages_sent, o.doodad_targets,
                        o.named_actor_unresolved, o.behaviors_added, o.behaviors_applied, o.behaviors_removed,
                        o.weapons_enabled, o.wanders_started, o.waves_formed, o.wave_units, o.wave_missing,
                        o.wave_trained, o.larva_halls, o.revealers_applied, o.autocasts_set, o.autocasts_refused,
                        o.autocasts_fired, o.placed_burrowed);
    }
    static auto fields(Planet& o) { return std::tie(o.id, o.state, o.text); }
    static auto fields(PlanetPanel& o) {
        return std::tie(o.created, o.planets, o.selected, o.back_enabled, o.dismiss_enabled, o.contact_state, o.background,
                        o.contact_model, o.contact_tint);
    }
    static auto fields(OrderedUnit& o) { return std::tie(o.handle, o.x, o.y, o.tick, o.ability); }
    static auto fields(Wave& o) { return std::tie(o.player, o.units, o.has_target, o.tx, o.ty, o.tick); }
    static auto fields(WaveAdd& o) { return std::tie(o.difficulty, o.count, o.type); }
    static auto fields(WaveSetup& o) {
        return std::tie(o.waypoints, o.target_kind, o.tx, o.ty, o.target_unit, o.target_players, o.use_units);
    }
    static auto fields(PendingWave& o) { return std::tie(o.w, o.legs, o.need, o.deadline); }
    static auto fields(WaveEscort& o) { return std::tie(o.unit, o.type, o.followed, o.offset, o.angle); }
    static auto fields(WavePlan& o) { return std::tie(o.gather_early, o.keep_alive, o.patrol, o.group, o.escorts); }
    static auto fields(LiveWave& o) {
        return std::tie(o.id, o.player, o.sent, o.units, o.need, o.picked, o.gathers, o.gather_early, o.keep_alive, o.gather, o.deadline, o.legs,
                        o.goal, o.goal_unit, o.tx, o.ty, o.target_players, o.group, o.escorts, o.sent_to);
    }
    static auto fields(RebuildMark& o) {
        return std::tie(o.type, o.player, o.structure, o.left, o.x, o.y, o.unit, o.state, o.agent, o.retry);
    }
    static auto fields(PostMore& o) { return std::tie(o.useable, o.enabled, o.added, o.given, o.count, o.used); }
    static auto fields(AiSettings& o) { return std::tie(o.known, o.on, o.combat, o.towns, o.harvests, o.guard_percent, o.near_town_only, o.left_posts, o.main_town, o.near_town_refill, o.actions_per_minute, o.movers); }
    static auto fields(TownRadii& o) { return std::tie(o.threat, o.building_call, o.threat_call); }
    static auto fields(TownCall& o) { return std::tie(o.home_x, o.home_y, o.x, o.y, o.returns); }
    static auto fields(Item& o) { return std::tie(o.unit, o.ready); }
    static auto fields(CameraStep& o) {
        return std::tie(o.kind, o.seq, o.aimed, o.x, o.y, o.whole, o.values, o.seconds, o.slow_part, o.tick);
    }
    static auto fields(ScriptScene& o) { return std::tie(o.path, o.camera, o.sound, o.start_tick, o.length, o.seq); }
    struct Screen {
        std::vector<Item> items;
        std::size_t items_seen = 0;
        std::vector<CameraStep> steps;
        std::uint64_t last_step = 0;
        ScriptScene scene;
        std::vector<std::uint8_t> heard;
        std::map<std::int64_t, std::int32_t> heard_ids;
        std::set<std::int64_t> unlit, untouched;
        std::map<std::string, std::int32_t> hookups;
        std::int32_t hookup_dialog = 0;
        std::set<std::int64_t> frames;
        std::vector<Skippable> around;
        std::int64_t lighting_since = 0, lighting_ticks = 0, closed_at = -1;
        std::vector<std::uint8_t> placed;
    };
    static auto fields(Screen& o) {
        return std::tie(o.items, o.items_seen, o.steps, o.last_step, o.scene, o.heard, o.heard_ids, o.unlit, o.untouched, o.hookups,
                        o.hookup_dialog, o.frames, o.around, o.lighting_since, o.lighting_ticks, o.closed_at, o.placed);
    }
    static Screen screen_of(const MissionScript& m) {
        Screen o;
        o.items = m.items_;
        if (!o.items.empty()) o.items_seen = m.pickups_seen_;
        o.steps = m.camera_steps_.steps();
        o.last_step = m.camera_steps_.last();
        o.scene = m.scene_;
        if (m.heard_ && (m.heard_->last() || !m.heard_->sounds().empty())) o.heard = m.heard_->save();
        o.heard_ids = m.heard_ids_;
        o.unlit = m.unhighlightable_;
        o.untouched = m.uncursorable_;
        o.hookups = m.hookups_;
        o.hookup_dialog = m.hookup_dialog_;
        o.frames = m.ui_frames_named_;
        o.around = m.skippable_around_;
        o.lighting_since = m.lighting_since_;
        o.lighting_ticks = m.lighting_ticks_;
        o.closed_at = m.story_closed_at_;
        for (std::size_t k = 0; k < m.transmissions_.size(); ++k)
            if (m.transmissions_[k].portrait.placed) {
                o.placed.resize(m.transmissions_.size(), 0);
                o.placed[k] = 1;
            }
        return o;
    }
    static bool nothing_in(const Screen& o) {
        return o.items.empty() && !o.last_step && !o.scene.seq && o.heard.empty() && o.heard_ids.empty() && o.unlit.empty() &&
               o.untouched.empty() && o.hookups.empty() && !o.hookup_dialog && o.frames.empty() && o.around.empty() &&
               !o.lighting_since && !o.lighting_ticks && o.closed_at == -1 && o.placed.empty();
    }
    static void take_screen(MissionScript& m, Screen& o, std::shared_ptr<ScriptSounds> heard) {
        m.items_ = std::move(o.items);
        m.pickups_seen_ = o.items_seen;
        m.camera_steps_.take(std::move(o.steps), o.last_step);
        m.scene_ = std::move(o.scene);
        if (m.heard_ && heard) {
            m.heard_ = std::move(heard);
            if (o.heard.empty()) m.mute_heard_again(true);
            m.start_room_noises(true);
        }
        m.heard_ids_ = std::move(o.heard_ids);
        m.unhighlightable_ = std::move(o.unlit);
        m.uncursorable_ = std::move(o.untouched);
        m.hookups_ = std::move(o.hookups);
        m.hookup_dialog_ = o.hookup_dialog;
        m.ui_frames_named_ = std::move(o.frames);
        m.skippable_around_ = std::move(o.around);
        m.lighting_since_ = o.lighting_since;
        m.lighting_ticks_ = o.lighting_ticks;
        m.story_closed_at_ = o.closed_at;
        for (std::size_t k = 0; k < o.placed.size() && k < m.transmissions_.size(); ++k) m.transmissions_[k].portrait.placed = o.placed[k] != 0;
    }
    struct Waves {
        std::set<int> ai;
        std::map<int, std::pair<sim::Fixed, sim::Fixed>> gather;
        std::map<int, WavePlan> plans;
        std::vector<LiveWave> live;
        bool has_rebuild = false;
        std::vector<RebuildMark> marks;
        std::set<std::int64_t> rebuilt;
        std::map<int, TownRadii> radii;
        std::map<std::int64_t, std::int64_t> hits;
        std::map<std::int64_t, TownCall> calls;
        Ending ending;
        Screen screen;
        std::shared_ptr<ScriptSounds> heard;
        std::map<int, AiSettings> settings;
        std::map<std::string, std::int64_t> counts;
        std::vector<PostMore> posts;
        GuardCounts guards;
    };
    static void take_waves(MissionScript& m, Waves& o) {
        std::tie(m.campaign_ai_, m.wave_gather_, m.wave_plans_, m.live_waves_) = std::tie(o.ai, o.gather, o.plans, o.live);
        for (std::size_t k = 0; k < o.marks.size(); ++k) {
            PostMore& more = o.marks[k].more;
            more.given = true;
            more.count = o.marks[k].left;
            if (k < o.posts.size()) more = o.posts[k];
        }
        if (o.has_rebuild) std::tie(m.rebuild_, m.rebuilt_units_) = std::tie(o.marks, o.rebuilt);
        m.guard_counts_ = o.guards;
        std::tie(m.town_radii_, m.town_hits_, m.town_calls_) = std::tie(o.radii, o.hits, o.calls);
        m.ending_ = o.ending;
        take_screen(m, o.screen, std::move(o.heard));
        m.ai_settings_ = o.settings;
        m.natives_.award_counts = o.counts;
        m.apply_ai_targets();
    }
    static void get_waves(StateReader& r, const script::ProgramHash& program, std::int64_t units, Waves& o) {
        const auto part = [&](script::StateKind kind, auto&... values) {
            std::vector<std::uint8_t> bytes;
            StateReader own;
            if (!open_part(r, kind, program, bytes, own)) return;
            (get(own, values), ...);
            if (!own.at_end()) r.reject();
        };
        if (r.ok() && !r.at_end()) part(script::StateKind::Waves, o.ai, o.gather, o.plans, o.live);
        if (!r.ok() || r.at_end()) return;
        part(script::StateKind::Rebuild, o.marks, o.rebuilt);
        o.has_rebuild = true;
        const auto known_unit = [units](std::int64_t h) { return h >= 0 && h <= units; };
        if (!std::all_of(o.marks.begin(), o.marks.end(), [&](const RebuildMark& m) {
                return m.state <= std::uint8_t(RebuildState::Over) && known_unit(m.unit) && known_unit(m.agent) &&
                       (m.state != std::uint8_t(RebuildState::Ordered) || m.agent > 0) &&
                       (m.state != std::uint8_t(RebuildState::Called) || m.unit > 0);
            }))
            r.reject();
        if (!r.ok() || r.at_end()) return;
        part(script::StateKind::Town, o.radii, o.hits, o.calls);
        const auto real_unit = [units](std::int64_t h) { return h >= 1 && h <= units; };
        if (!std::all_of(o.hits.begin(), o.hits.end(), [&](const auto& e) { return real_unit(e.first) && real_unit(e.second); }) ||
            !std::all_of(o.calls.begin(), o.calls.end(), [&](const auto& e) { return real_unit(e.first); }))
            r.reject();
        if (r.ok() && !r.at_end()) part(script::StateKind::Ending, o.ending);
        if (!r.ok() || r.at_end()) return;
        part(script::StateKind::Screen, o.screen);
        std::string why;
        if (!std::all_of(o.screen.items.begin(), o.screen.items.end(), [units](const Item& i) { return std::int64_t(i.unit) < units; }) ||
            std::int64_t(o.screen.items_seen) > units || (o.heard && !o.screen.heard.empty() && !o.heard->restore(o.screen.heard, why)))
            r.reject();
        if (r.ok() && !r.at_end()) part(script::StateKind::AiSettings, o.settings);
        if (r.ok() && !r.at_end()) part(script::StateKind::AwardCounts, o.counts);
        if (!r.ok() || r.at_end()) return;
        part(script::StateKind::Posts, o.posts, o.guards.general, o.guards.specific);
        if (o.posts.size() != o.marks.size()) r.reject();
    }
    static bool known(const std::vector<PendingWave>& pending, const std::vector<LiveWave>& live, std::int64_t units) {
        const auto all = [units](const std::vector<std::int64_t>& hs) {
            return std::all_of(hs.begin(), hs.end(), [units](std::int64_t h) { return h >= 1 && h <= units; });
        };
        return std::all_of(pending.begin(), pending.end(), [&](const PendingWave& p) { return all(p.w.units); }) &&
               std::all_of(live.begin(), live.end(), [&](const LiveWave& w) { return w.goal <= std::uint8_t(WaveGoal::Hunt) && all(w.units); });
    }
    static auto fields(Ending& o) { return std::tie(o.called, o.left, o.film, o.film_start, o.film_end, o.quiet_from); }
    static auto fields(Revealer& o) { return std::tie(o.player, o.region, o.enabled, o.destroyed, o.world_id); }
    static auto fields(Skippable& o) { return std::tie(o.thread, o.depth, o.fn, o.on_skip, o.test_conds); }

    static auto members(MissionScript& m) {
        return std::tie(m.placed_to_world_,
                        m.types_,
                        m.alive_,
                        m.hidden_,
                        m.last_created_,
                        m.last_created_group_,
                        m.last_cargo_,
                        m.last_cargo_group_,
                        m.last_bank_,
                        m.last_actor_,
                        m.last_site_,
                        m.deaths_seen_,
                        m.created_,
                        m.game_over_player_,
                        m.game_over_type_,
                        m.difficulty_,
                        m.handicap_,
                        m.handicap_seen_,
                        m.supply_limits_,
                        m.autocast_,
                        m.cargo_holder_,
                        m.unit_event_fires_,
                        m.region_state_,
                        m.region_fires_,
                        m.prop_seen_,
                        m.camera_,
                        m.const_cache_,
                        m.banks_,
                        m.transmissions_,
                        m.pings_,
                        m.objectives_,
                        m.victory_panel_,
                        m.transition_,
                        m.presentation_,
                        m.music_,
                        m.ui_frames_,
                        m.selections_,
                        m.selection_seq_,
                        m.skippable_,
                        m.skips_,
                        m.wstats_,
                        m.ordered_,
                        m.actor_msgs_,
                        m.behaviors_,
                        m.wave_adds_,
                        m.wave_setup_,
                        m.in_wave_,
                        m.pending_waves_,
                        m.waves_,
                        m.waves_sent_,
                        m.conv_values_,
                        m.tech_disallowed_,
                        m.upgrade_levels_,
                        m.revealers_,
                        m.timed_reveals_,
                        m.vis_mask_on_,
                        m.vis_fog_on_,
                        m.alliances_,
                        m.player_states_,
                        m.custom_values_,
                        m.table_instance_,
                        m.unsupported_);
    }

    template <class T>
    static constexpr std::size_t kWrittenApart = std::is_same_v<T, HandicapSeen> ? 4 : std::is_same_v<T, SpeakerRef> || std::is_same_v<T, PlanetPanel> || std::is_same_v<T, RebuildMark> || std::is_same_v<T, Music> ? 1 : 0;
    template <class... T>
    static void saved(const T&...) {}
    template <class... T>
    static void left(const T&...) {}
    static void every_member(const MissionScript& m) {
        const auto& [
            unsupported_, unbound_reported_, effect_names_, weapon_effect_names_, pickups_, items_, pickups_seen_, handicap_,
            supply_limits_, in_step_, handicap_seen_, autocast_, cargo_holder_, unit_event_fires_, region_state_, region_fires_, rt_,
            world_, placed_to_world_, placed_absent_, points_, regions_, types_, alive_, no_fly_, last_created_, last_created_group_,
            last_cargo_, player_offset_, camera_, camera_steps_, const_cache_, last_cargo_group_, deaths_seen_, created_, game_over_player_,
            game_over_type_, ending_, film_length_, loops_, player_loops_, idle_waits_, played_sounds_, sound_source_, heard_, heard_ids_,
            scene_, dialogs_, subtitle_dialog_, hub_, room_, dev_calls_, dev_calls_read_, room_rules_, room_natives_, attach_point_, data_,
            playable_, map_color_, cameras_, doodads_, doodad_pos_, point_create_, point_send_, doodad_message_, hidden_, unhighlightable_,
            uncursorable_, placed_not_created_, difficulty_, sound_length_, bank_dir_, bank_files_, bank_writes_, bank_write_failures_,
            purchases_, bank_rerun_, rerun_banks_, unwritten_banks_, banks_compared_, live_banks_, written_banks_, map_from_install_,
            banks_, last_bank_, transmissions_, pings_, sounds_, objectives_, marks_, tags_, portrait_lengths_, portraits_, hookups_,
            unit_cursors_, hookup_dialog_, story_, store_categories_, store_group_category_, story_closed_at_, store_category_states_,
            planet_panel_, panel_difficulty_, story_lighting_, lighting_since_, lighting_ticks_, talk_, talk_defs_, textures_, type_anims_,
            type_anim_seq_, planet_ids_, conv_nodes_, next_difficulty_, saved_banks_, cat_, height_, ability_order_,
            order_refusals_, card_autocast_, ability_orders_held_, ability_namer_, order_released_, ability_booker_, actor_message_,
            last_actor_, last_site_, wstats_, ordered_, waves_, actor_msgs_, default_behaviors_, behaviors_, beh_refs_, type_protos_,
            wave_adds_, wave_setup_, in_wave_, pending_waves_, campaign_ai_, wave_gather_, wave_plans_, live_waves_, ai_settings_, rebuild_,
            rebuilt_units_, guard_counts_, guard_makers_, town_radii_, town_hits_, town_calls_, conv_, conv_values_, tech_disallowed_, suppressed_, upgrade_levels_,
            revealers_, vis_mask_on_, vis_fog_on_, timed_reveals_, waves_sent_, run_report_, player_control_, ui_frames_, ui_frames_named_,
            victory_panel_, transition_, presentation_, music_, natives_, step_casts_, ground_, ground_seq_, player_start_, player_race_, player_name_,
            selections_, selection_seq_, prop_seen_, skippable_, skippable_around_, skips_, alliances_, player_states_, custom_values_,
            table_instance_] = m;
        saved(
            unsupported_, items_, pickups_seen_, handicap_, supply_limits_, handicap_seen_, autocast_, cargo_holder_, unit_event_fires_,
            region_state_, region_fires_, rt_, placed_to_world_, types_, alive_, last_created_, last_created_group_, last_cargo_,
            player_offset_, camera_, camera_steps_, const_cache_, last_cargo_group_, deaths_seen_, created_, game_over_player_,
            game_over_type_, ending_, loops_, player_loops_, idle_waits_, played_sounds_, heard_, heard_ids_, scene_, dialogs_,
            subtitle_dialog_, hub_, room_, room_rules_, data_, hidden_, unhighlightable_, uncursorable_, difficulty_, purchases_,
            rerun_banks_, banks_, last_bank_, transmissions_, pings_, objectives_, marks_, tags_, talk_, portraits_, hookups_,
            unit_cursors_, hookup_dialog_, story_, store_categories_, store_group_category_, story_closed_at_, store_category_states_,
            planet_panel_, panel_difficulty_, story_lighting_, lighting_since_, lighting_ticks_, type_anims_, type_anim_seq_, planet_ids_,
            conv_nodes_, next_difficulty_, saved_banks_, last_actor_, last_site_, wstats_, ordered_, waves_, actor_msgs_, behaviors_,
            beh_refs_, wave_adds_, wave_setup_, in_wave_, pending_waves_, campaign_ai_, wave_gather_, wave_plans_, live_waves_,
            ai_settings_, rebuild_, rebuilt_units_, guard_counts_, town_radii_, town_hits_, town_calls_, conv_values_, tech_disallowed_, upgrade_levels_,
            revealers_, vis_mask_on_, vis_fog_on_, timed_reveals_, waves_sent_, ui_frames_, ui_frames_named_, victory_panel_, transition_,
            presentation_, music_, natives_, ground_, ground_seq_, selections_, selection_seq_, prop_seen_, skippable_, skippable_around_,
            skips_, alliances_, player_states_, custom_values_, table_instance_);
        left(
            unbound_reported_, effect_names_, weapon_effect_names_, pickups_, placed_absent_, points_, regions_, no_fly_, film_length_,
            dev_calls_, dev_calls_read_, room_natives_, attach_point_, playable_, map_color_, cameras_, doodads_, doodad_pos_,
            point_create_, point_send_, doodad_message_, placed_not_created_, sound_length_, bank_dir_, bank_files_, bank_writes_,
            bank_write_failures_, bank_rerun_, unwritten_banks_, banks_compared_, live_banks_, written_banks_, map_from_install_, sounds_,
            portrait_lengths_, talk_defs_, textures_, cat_, height_, ability_order_, order_refusals_, card_autocast_,
            ability_orders_held_, ability_namer_, order_released_, ability_booker_, actor_message_, default_behaviors_, type_protos_, conv_,
            suppressed_, run_report_, player_control_, player_start_, player_race_, player_name_, in_step_, world_, sound_source_, guard_makers_, step_casts_);
    }

    template <typename T>
    static void put(StateWriter& w, const T& v) {
        if constexpr (std::is_same_v<T, bool>) {
            w.flag(v);
        } else if constexpr (std::is_same_v<T, std::string>) {
            w.text(v);
        } else if constexpr (std::is_same_v<T, sim::Fixed>) {
            w.i32(v.raw());
        } else if constexpr (std::is_same_v<T, double>) {
            w.bits(v);
        } else if constexpr (std::is_same_v<T, float>) {
            w.bits(double(v));
        } else if constexpr (std::is_same_v<T, BankStoreValue::Type>) {
            w.u8(std::uint8_t(v));
        } else if constexpr (std::is_same_v<T, CameraStepKind>) {
            w.u8(std::uint8_t(v));
        } else if constexpr (std::is_integral_v<T> && sizeof(T) == 1) {
            w.u8(std::uint8_t(v));
        } else if constexpr (std::is_integral_v<T>) {
            put_int(w, std::int64_t(v));
        } else if constexpr (is_a<T, std::pair>::value) {
            put(w, v.first);
            put(w, v.second);
        } else if constexpr (is_a<T, std::vector>::value || is_a<T, std::map>::value || is_a<T, std::set>::value) {
            w.count(v.size());
            for (const auto& e : v) put(w, e);
        } else if constexpr (is_a<T, std::unordered_map>::value) {
            std::map<typename T::key_type, const typename T::mapped_type*> sorted;
            for (const auto& [k, e] : v) sorted.emplace(k, &e);
            w.count(sorted.size());
            for (const auto& [k, e] : sorted) {
                put(w, k);
                put(w, *e);
            }
        } else if constexpr (std::is_same_v<T, CameraRequest>) {
            put(w, v.x);
            put(w, v.y);
            put(w, v.seq);
        } else if constexpr (std::is_same_v<T, Transmission>) {
            auto [end, start, speaker, text, portrait, sound] = fields(const_cast<T&>(v));
            put(w, end);
            put(w, start);
            put(w, speaker);
            put(w, text);
            put(w, portrait);
            if (w.version() != script::kFirstRunVersion) put(w, sound);
        } else {
            static_assert(core::ListsAll<T, decltype(fields(const_cast<T&>(v))), kWrittenApart<T>>::value, "a member is not in the list of its struct");
            std::apply([&w](const auto&... f) { (put(w, f), ...); }, fields(const_cast<T&>(v)));
        }
    }

    template <typename T>
    static void put_kept(StateWriter& w, const T& v, std::int64_t now) {
        if (script::state_keeps_diaries()) return put(w, v);
        if constexpr (std::is_same_v<T, std::vector<OrderedUnit>>) {
            put(w, T{});
        } else if constexpr (std::is_same_v<T, std::vector<Transmission>>) {
            w.count(v.size());
            for (const Transmission& t : v) {
                if (t.end_tick > now) {
                    put(w, t);
                    continue;
                }
                Transmission over;
                over.end_tick = t.end_tick;
                over.start_tick = t.start_tick;
                over.sound = t.sound;
                put(w, over);
            }
        } else {
            put(w, v);
        }
    }

    template <typename T>
    static void get(StateReader& r, T& v) {
        if constexpr (std::is_same_v<T, bool>) {
            v = r.flag();
        } else if constexpr (std::is_same_v<T, std::string>) {
            v = r.text();
        } else if constexpr (std::is_same_v<T, sim::Fixed>) {
            v = sim::Fixed::from_raw(r.i32());
        } else if constexpr (std::is_same_v<T, double>) {
            v = r.bits();
        } else if constexpr (std::is_same_v<T, float>) {
            v = float(r.bits());
        } else if constexpr (std::is_same_v<T, BankStoreValue::Type>) {
            const std::uint8_t k = r.u8();
            if (k > std::uint8_t(BankStoreValue::Type::Point)) r.reject();
            v = BankStoreValue::Type(k);
        } else if constexpr (std::is_same_v<T, CameraStepKind>) {
            const std::uint8_t k = r.u8();
            if (k > std::uint8_t(CameraStepKind::LookAt)) r.reject();
            v = CameraStepKind(k);
        } else if constexpr (std::is_integral_v<T> && sizeof(T) == 1) {
            v = T(r.u8());
        } else if constexpr (std::is_integral_v<T>) {
            const std::int64_t k = get_int(r);
            v = T(k);
            if (std::int64_t(v) != k) r.reject();
        } else if constexpr (is_a<T, std::pair>::value) {
            get(r, v.first);
            get(r, v.second);
        } else if constexpr (is_a<T, std::vector>::value) {
            const std::size_t n = r.count(1);
            for (std::size_t k = 0; k < n && r.ok(); ++k) get(r, v.emplace_back());
        } else if constexpr (is_a<T, std::set>::value) {
            const std::size_t n = r.count(1);
            for (std::size_t k = 0; k < n && r.ok(); ++k) {
                typename T::key_type e{};
                get(r, e);
                if (!v.insert(std::move(e)).second) r.reject();
            }
        } else if constexpr (is_a<T, std::map>::value || is_a<T, std::unordered_map>::value) {
            const std::size_t n = r.count(2);
            for (std::size_t k = 0; k < n && r.ok(); ++k) {
                typename T::key_type key{};
                get(r, key);
                const auto [it, fresh] = v.try_emplace(std::move(key));
                if (!fresh) r.reject();
                get(r, it->second);
            }
        } else if constexpr (std::is_same_v<T, CameraRequest>) {
            get(r, v.x);
            get(r, v.y);
            get(r, v.seq);
        } else if constexpr (std::is_same_v<T, Transmission>) {
            get(r, v.end_tick);
            get(r, v.start_tick);
            get(r, v.speaker);
            get(r, v.text);
            get(r, v.portrait);
            if (r.version() != script::kFirstRunVersion) get(r, v.sound);
        } else {
            std::apply([&r](auto&... f) { (get(r, f), ...); }, fields(v));
        }
    }

    template <typename... T>
    static std::tuple<T...> values_of(const std::tuple<T&...>&) {
        return {};
    }
};

bool MissionScript::save_state(std::vector<std::uint8_t>& out, std::string& error) const {
    return write_state(out, error, true);
}

bool MissionScript::write_state(std::vector<std::uint8_t>& out, std::string& error, bool with_screen) const {
    if (in_step_) {
        error = "mission state cannot be saved during a step";
        return false;
    }
    StateWriter w;
    put_int(w, world_.tick());
    put_int(w, std::int64_t(world_.units().size()));
    w.u64(world_.state_hash());
    put_int(w, player_offset_);
    if (!rt_.write_state(w, error)) return false;
    const std::int64_t now = rt_.vm().now();
    std::apply([&w, now](const auto&... m) { (StateAccess::put_kept(w, m, now), ...); },
               StateAccess::members(const_cast<MissionScript&>(*this)));
    auto put_loops = [&](const std::unordered_map<std::uint32_t, std::vector<GroupLoop>>& all) {
        std::map<std::uint32_t, std::vector<GroupLoop>> loops;
        for (const auto& [id, v] : all) {
            const script::Thread* t = const_cast<script::Vm&>(rt_.vm()).thread(id);
            if (t && !v.empty()) loops.emplace(id, v);
        }
        StateAccess::put(w, loops);
    };
    put_loops(loops_);
    StateAccess::put(w, beh_refs_);
    if (!rt_.vm().first_run_version()) {
        put_loops(player_loops_);
        StateAccess::put(w, idle_waits_);
        StateAccess::put(w, played_sounds_);
        const script::ProgramHash program = script::program_hash(rt_.vm().program());
        StateWriter natives;
        natives_.save(natives);
        put_part(w, script::StateKind::Natives, program, natives);
        auto part = [&](script::StateKind kind, const auto&... values) {
            StateWriter own;
            (StateAccess::put(own, values), ...);
            put_part(w, kind, program, own);
        };
        part(script::StateKind::ConversationNodes, conv_nodes_);
        part(script::StateKind::MissionPanel, planet_panel_, panel_difficulty_, planet_ids_);
        part(script::StateKind::NextDifficulty, next_difficulty_);
        part(script::StateKind::SavedBanks, saved_banks_);
        part(script::StateKind::StoryView, camera_.values, camera_.model_unit, story_lighting_, camera_.model_camera);
        part(script::StateKind::TypeAnims, type_anims_);
        StateWriter dialogs;
        dialogs_.write(dialogs);
        put_int(dialogs, subtitle_dialog_);
        if (!marks_.empty()) marks_.save(dialogs);
        put_part(w, script::StateKind::Dialogs, program, dialogs);
        StateWriter talk;
        write_talk(talk);
        put_part(w, script::StateKind::Conversations, program, talk);
        StateWriter story;
        story_.save(story);
        StateAccess::put(story, store_categories_);
        StateAccess::put(story, store_group_category_);
        StateAccess::put(story, unit_cursors_);
        if (story_.has_more() || !store_category_states_.empty()) {
            story_.save_more(story);
            StateAccess::put(story, store_category_states_);
        }
        put_part(w, script::StateKind::StoryPanels, program, story);
        StateWriter tags;
        tags_.write(tags);
        put_part(w, script::StateKind::TextTags, program, tags);
        StateWriter portraits;
        portraits_->write(portraits);
        put_part(w, script::StateKind::Portraits, program, portraits);
        const StateAccess::Screen screen = with_screen ? StateAccess::screen_of(*this) : StateAccess::Screen{};
        Ending ending = ending_;
        if (!with_screen && !ending.left) ending.called = false;
        const bool posted = !GuardPosts::old() && (!placed_to_world_.empty() || !rebuild_.empty() || !guard_counts_.general.empty() || !guard_counts_.specific.empty());
        const bool counted = !natives_.award_counts.empty() || posted;
        const bool shown = !StateAccess::nothing_in(screen) || !ai_settings_.empty() || counted, ended = !ending.empty() || shown, late = !last_parts_empty() || ended, town = !town_empty() || ended;
        if (!hub_.empty() || !data_.empty() || !room_.empty() || !ground_.empty() || late) {
            StateWriter view;
            hub_.save(view);
            put_part(w, script::StateKind::HubView, program, view);
            StateWriter data;
            data_.save(data);
            put_part(w, script::StateKind::MissionData, program, data);
            if (!room_.empty() || !ground_.empty() || late) {
                StateWriter room;
                room_.save(room);
                put_part(w, script::StateKind::Rooms, program, room);
            }
            if (!ground_.empty() || late) {
                StateWriter ground;
                StateIo::put(ground, ground_);
                put_part(w, script::StateKind::Ground, program, ground);
            }
            if (late) part(script::StateKind::Waves, campaign_ai_, wave_gather_, wave_plans_, live_waves_);
            if (!rebuild_.empty() || town) part(script::StateKind::Rebuild, rebuild_, rebuilt_units_);
            if (town) part(script::StateKind::Town, town_radii_, town_hits_, town_calls_);
            if (ended) part(script::StateKind::Ending, ending);
            if (shown) part(script::StateKind::Screen, screen);
            if (!ai_settings_.empty() || counted) part(script::StateKind::AiSettings, ai_settings_);
            if (counted) part(script::StateKind::AwardCounts, natives_.award_counts);
            if (posted) {
                std::vector<PostMore> posts;
                for (const RebuildMark& m : rebuild_) posts.push_back(m.more);
                part(script::StateKind::Posts, posts, guard_counts_.general, guard_counts_.specific);
            }
        }
    }
    out = w.finish(script::StateKind::Mission, script::program_hash(rt_.vm().program()));
    return true;
}

template <class T>
static void read_whole_part(StateReader& r, script::StateKind kind, const script::ProgramHash& program, T& value) {
    std::vector<std::uint8_t> bytes;
    StateReader part;
    if (open_part(r, kind, program, bytes, part) && (!value.read(part) || !part.at_end())) r.reject();
}

template <class Room> static void take_room(Room& live, Room& read) {
    read.placed_looks = std::move(live.placed_looks);
    read.whole_map = live.whole_map;
    live = std::move(read);
}

static bool read_late_parts(StateReader& r, const script::ProgramHash& program, HubViewState& view, MissionDataState& data, RoomState& room,
                            GroundState& ground) {
    std::vector<std::uint8_t> bytes, more, last, cut;
    StateReader part, next, rooms, grounds;
    if (!open_part(r, script::StateKind::HubView, program, bytes, part) || !view.restore(part) || !part.at_end()) return false;
    if (!open_part(r, script::StateKind::MissionData, program, more, next) || !data.restore(next) || !next.at_end()) return false;
    if (r.at_end()) return true;
    if (!open_part(r, script::StateKind::Rooms, program, last, rooms) || !room.restore(rooms) || !rooms.at_end()) return false;
    if (r.at_end()) return true;
    if (!open_part(r, script::StateKind::Ground, program, cut, grounds)) return false;
    StateIo::get(grounds, ground);
    return grounds.at_end() && std::is_sorted(ground.hidden_cells.begin(), ground.hidden_cells.end());
}

static void read_windows(StateReader& r, const script::ProgramHash& program, DialogSystem& dialogs, std::int32_t& subtitle_dialog, ScreenMarks& marks) {
    std::vector<std::uint8_t> bytes;
    StateReader part;
    if (!open_part(r, script::StateKind::Dialogs, program, bytes, part)) return;
    if (!dialogs.read(part)) r.reject();
    subtitle_dialog = std::int32_t(get_int(part));
    if (r.ok() && part.ok() && !part.at_end()) marks.restore(part);
    if (!part.ok() || !part.at_end()) r.reject();
}

std::vector<std::uint8_t> MissionScript::save_rest() const {
    StateWriter w;
    const ScreenState& s = hub_.screens;
    for (const std::int64_t v : {std::int64_t(purchases_), natives_.effects_cleared, s.help_asked_at, std::int64_t(s.help_asked), std::int64_t(s.help_page),
                                 planet_panel_.left_view})
        w.i64(v);
    w.count(handicap_seen_.size());
    for (const HandicapSeen& h : handicap_seen_) {
        w.i32(h.player);
        for (const std::uint64_t v : {h.write_hp, h.write_sh, h.levels}) w.u64(v);
    }
    return w.finish(script::StateKind::Rest, script::program_hash(rt_.vm().program()));
}

bool MissionScript::restore_rest(const std::vector<std::uint8_t>& in) {
    StateReader r;
    std::string why;
    if (!r.open(in, script::StateKind::Rest, script::program_hash(rt_.vm().program()), why)) return false;
    std::array<std::int64_t, 6> v{};
    for (std::int64_t& one : v) one = r.i64();
    std::vector<HandicapSeen> seen = handicap_seen_;
    if (r.count(1) != seen.size()) return false;
    for (HandicapSeen& h : seen) {
        h.player = r.i32();
        for (std::uint64_t* one : {&h.write_hp, &h.write_sh, &h.levels}) *one = r.u64();
    }
    if (!r.ok() || !r.at_end()) return false;
    handicap_seen_ = std::move(seen);
    purchases_ = std::size_t(v[0]);
    natives_.effects_cleared = v[1];
    ScreenState& s = hub_.screens;
    s.help_asked_at = v[2];
    s.help_asked = PlayerMask(v[3]);
    s.help_page = std::int32_t(v[4]);
    planet_panel_.left_view = v[5];
    if (!bank_writes_ && !bank_dir_.empty() && !bank_files_old()) rerun_banks_ = saved_banks_;
    return true;
}

bool MissionScript::restore_state(const std::vector<std::uint8_t>& in, std::string& error) {
    if (restore_parts(in, error)) return true;
    std::string again;
    set_room_rules(!room_rules_);
    if (restore_parts(in, again)) {
        error.clear();
        return true;
    }
    set_room_rules(!room_rules_);
    return false;
}

bool MissionScript::restore_parts(const std::vector<std::uint8_t>& in, std::string& error) {
    if (in_step_) {
        error = "mission state cannot be restored during a step";
        return false;
    }
    StateReader r;
    if (!r.open(in, script::StateKind::Mission, script::program_hash(rt_.vm().program()), error)) return false;
    const std::int64_t tick = get_int(r), units = get_int(r);
    const std::uint64_t hash = r.u64();
    const std::int64_t offset = get_int(r);
    if (r.ok() && (tick != world_.tick() || units != std::int64_t(world_.units().size()) || hash != world_.state_hash())) {
        error = "mission state belongs to another world state: saved at tick " + std::to_string(tick) + " with " +
                std::to_string(units) + " units, the world is at tick " + std::to_string(world_.tick()) + " with " +
                std::to_string(world_.units().size());
        return false;
    }
    if (r.ok() && offset != player_offset_) {
        error = "mission state needs the player offset " + std::to_string(offset);
        return false;
    }
    script::ScriptRuntime::State runtime;
    if (!rt_.read_state(r, runtime, error)) return false;
    auto own = StateAccess::members(*this);
    auto values = StateAccess::values_of(own);
    std::apply([&r](auto&... m) { (StateAccess::get(r, m), ...); }, values);
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> loops;
    StateAccess::get(r, loops);
    std::unordered_map<std::string, sim::EffectRef> behaviors;
    StateAccess::get(r, behaviors);
    std::unordered_map<std::uint32_t, std::vector<GroupLoop>> player_loops;
    std::vector<IdleWait> idle_waits;
    std::vector<PlayedSound> played_sounds;
    NativeState natives;
    std::map<std::string, int> conv_nodes;
    PlanetPanel panel;
    int panel_difficulty = 0, planet_ids = 0, next_difficulty = 0;
    std::map<std::string, std::string> saved_banks;
    std::vector<std::pair<std::string, float>> camera_values;
    std::int64_t camera_unit = 0;
    std::string camera_name, lighting;
    TypeAnims type_anims;
    DialogSystem dialogs;
    std::int32_t subtitle_dialog = 0;
    ScreenMarks marks;
    StoryPanels story;
    std::vector<std::pair<int, std::string>> store_categories;
    std::map<std::int32_t, int> store_group_category;
    std::map<int, int> store_category_states;
    std::map<std::uint32_t, std::string> unit_cursors;
    TextTags tags;
    std::unique_ptr<Portraits> portraits = std::make_unique<Portraits>(portrait_lengths_);
    HubViewState view;
    MissionDataState mission_data;
    RoomState room;
    StateAccess::Waves waves;
    if (sound_source_) waves.heard = std::make_shared<ScriptSounds>(*sound_source_);
    GroundState ground;
    std::vector<std::uint8_t> talk_bytes;
    StateReader talk;
    bool has_talk = false;
    if (r.version() != script::kFirstRunVersion) {
        StateAccess::get(r, player_loops);
        StateAccess::get(r, idle_waits);
        StateAccess::get(r, played_sounds);
        const script::ProgramHash program = script::program_hash(rt_.vm().program());
        std::vector<std::uint8_t> bytes;
        StateReader part;
        if (open_part(r, script::StateKind::Natives, program, bytes, part) && (!natives.restore(part) || !part.at_end())) r.reject();
        auto own_part = [&](script::StateKind kind, auto&... values) {
            StateReader own;
            if (!open_part(r, kind, program, bytes, own)) return;
            (StateAccess::get(own, values), ...);
            if (!own.at_end()) r.reject();
        };
        own_part(script::StateKind::ConversationNodes, conv_nodes);
        own_part(script::StateKind::MissionPanel, panel, panel_difficulty, planet_ids);
        own_part(script::StateKind::NextDifficulty, next_difficulty);
        own_part(script::StateKind::SavedBanks, saved_banks);
        own_part(script::StateKind::StoryView, camera_values, camera_unit, lighting, camera_name);
        own_part(script::StateKind::TypeAnims, type_anims);
        read_windows(r, program, dialogs, subtitle_dialog, marks);
        has_talk = open_part(r, script::StateKind::Conversations, program, talk_bytes, talk);
        std::vector<std::uint8_t> story_bytes;
        StateReader story_part;
        if (open_part(r, script::StateKind::StoryPanels, program, story_bytes, story_part)) {
            if (!story.restore(story_part)) r.reject();
            StateAccess::get(story_part, store_categories);
            StateAccess::get(story_part, store_group_category);
            StateAccess::get(story_part, unit_cursors);
            if (r.ok() && !story_part.at_end()) {
                if (!story.restore_more(story_part)) r.reject();
                StateAccess::get(story_part, store_category_states);
            }
            if (!story_part.at_end()) r.reject();
        }
        read_whole_part(r, script::StateKind::TextTags, program, tags);
        read_whole_part(r, script::StateKind::Portraits, program, *portraits);
        if (r.ok() && !r.at_end() && !read_late_parts(r, program, view, mission_data, room, ground)) r.reject();
        StateAccess::get_waves(r, program, units, waves);
    }
    if (!StateAccess::known(std::get<std::vector<PendingWave>>(values), waves.live, units)) r.reject();
    for (const auto& [name, ref] : behaviors)
        if (ref != sim::kNoEffect && (ref < 0 || std::size_t(ref) >= world_.effect_count())) r.reject();
    if (!r.at_end() || (has_talk && (!read_talk(talk) || !talk.at_end()))) {
        error = "mission state is damaged: " + damaged_part(r.at_end() ? script::StateKind::Conversations : r.part());
        return false;
    }
    rt_.adopt(std::move(runtime));
    own = std::move(values);
    loops_ = std::move(loops);
    beh_refs_ = std::move(behaviors);
    player_loops_ = std::move(player_loops);
    idle_waits_ = std::move(idle_waits);
    played_sounds_ = std::move(played_sounds);
    mute_heard_again(false);
    natives_ = std::move(natives);
    mute_heard_again(true);
    conv_nodes_ = std::move(conv_nodes);
    planet_panel_ = std::move(panel);
    panel_difficulty_ = panel_difficulty;
    planet_ids_ = planet_ids;
    next_difficulty_ = next_difficulty;
    saved_banks_ = std::move(saved_banks);
    camera_.values = std::move(camera_values);
    camera_.model_unit = camera_unit;
    camera_.model_camera = std::move(camera_name);
    story_lighting_ = std::move(lighting);
    type_anims_ = std::move(type_anims);
    dialogs_ = std::move(dialogs);
    subtitle_dialog_ = subtitle_dialog;
    marks_ = std::move(marks);
    story_ = std::move(story);
    unit_cursors_ = std::move(unit_cursors);
    tags_ = std::move(tags);
    hub_ = std::move(view);
    data_ = std::move(mission_data);
    StateAccess::take_waves(*this, waves);
    take_room(room_, room);
    ground_ = std::move(ground);
    ++ground_seq_;
    portraits_ = std::move(portraits);
    portraits_->set_instant_load(true);
    seat_lines();
    store_categories_ = std::move(store_categories);
    store_group_category_ = std::move(store_group_category);
    store_category_states_ = std::move(store_category_states);
    ++type_anim_seq_;
    return true;
}

}

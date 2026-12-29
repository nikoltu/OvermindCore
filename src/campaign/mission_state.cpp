#include <tuple>
#include <type_traits>

#include "omc/campaign/mission_script.hpp"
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

bool open_part(StateReader& r, script::StateKind kind, const script::ProgramHash& program, std::vector<std::uint8_t>& bytes, StateReader& part) {
    bytes.clear();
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
        return std::tie(o.soundtrack, o.fallback, o.paused, o.continuous, o.seq, o.plays, o.stops);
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
        return std::tie(o.created, o.planets, o.selected, o.back_enabled, o.dismiss_enabled, o.contact_state, o.background);
    }
    static auto fields(OrderedUnit& o) { return std::tie(o.handle, o.x, o.y, o.tick, o.ability); }
    static auto fields(Wave& o) { return std::tie(o.player, o.units, o.has_target, o.tx, o.ty, o.tick); }
    static auto fields(WaveAdd& o) { return std::tie(o.difficulty, o.count, o.type); }
    static auto fields(WaveSetup& o) {
        return std::tie(o.waypoints, o.target_kind, o.tx, o.ty, o.target_unit, o.target_players, o.use_units);
    }
    static auto fields(PendingWave& o) { return std::tie(o.w, o.legs, o.need, o.deadline); }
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
            std::apply([&w](const auto&... f) { (put(w, f), ...); }, fields(const_cast<T&>(v)));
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
    std::apply([&w](const auto&... m) { (StateAccess::put(w, m), ...); },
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
        if (!hub_.empty() || !data_.empty() || !room_.empty()) {
            StateWriter view;
            hub_.save(view);
            put_part(w, script::StateKind::HubView, program, view);
            StateWriter data;
            data_.save(data);
            put_part(w, script::StateKind::MissionData, program, data);
            if (!room_.empty()) {
                StateWriter room;
                room_.save(room);
                put_part(w, script::StateKind::Rooms, program, room);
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

static bool read_late_parts(StateReader& r, const script::ProgramHash& program, HubViewState& view, MissionDataState& data, RoomState& room) {
    std::vector<std::uint8_t> bytes, more, last;
    StateReader part, next, rooms;
    if (!open_part(r, script::StateKind::HubView, program, bytes, part) || !view.restore(part) || !part.at_end()) return false;
    if (!open_part(r, script::StateKind::MissionData, program, more, next) || !data.restore(next) || !next.at_end()) return false;
    return r.at_end() || (open_part(r, script::StateKind::Rooms, program, last, rooms) && room.restore(rooms) && rooms.at_end());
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
    std::string camera_name;
    std::string lighting;
    TypeAnims type_anims;
    DialogSystem dialogs;
    std::int32_t subtitle_dialog = 0;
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
        std::vector<std::uint8_t> dialog_bytes;
        StateReader dialog_part;
        if (open_part(r, script::StateKind::Dialogs, program, dialog_bytes, dialog_part)) {
            if (!dialogs.read(dialog_part)) r.reject();
            subtitle_dialog = std::int32_t(get_int(dialog_part));
            if (!dialog_part.at_end()) r.reject();
        }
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
        if (r.ok() && !r.at_end() && !read_late_parts(r, program, view, mission_data, room)) r.reject();
    }
    for (const PendingWave& p : std::get<std::vector<PendingWave>>(values))
        for (std::int64_t h : p.w.units)
            if (h < 1 || h > units) r.reject();
    for (const auto& [name, ref] : behaviors)
        if (ref != sim::kNoEffect && (ref < 0 || std::size_t(ref) >= world_.effect_count())) r.reject();
    if (!r.at_end() || (has_talk && (!read_talk(talk) || !talk.at_end()))) {
        error = "mission state is damaged";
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
    story_ = std::move(story);
    unit_cursors_ = std::move(unit_cursors);
    tags_ = std::move(tags);
    hub_ = std::move(view);
    data_ = std::move(mission_data);
    room_ = std::move(room);
    portraits_ = std::move(portraits);
    portraits_->set_instant_load(true);
    store_categories_ = std::move(store_categories);
    store_group_category_ = std::move(store_group_category);
    store_category_states_ = std::move(store_category_states);
    ++type_anim_seq_;
    return true;
}

}

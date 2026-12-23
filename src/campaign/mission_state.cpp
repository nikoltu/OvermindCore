#include <tuple>
#include <type_traits>

#include "omc/campaign/mission_script.hpp"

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

}

struct MissionScript::StateAccess {
    static auto fields(HandicapSeen& o) { return std::tie(o.init, o.type_id, o.base_hp, o.base_sh, o.set_hp, o.set_sh); }
    static auto fields(Autocast& o) {
        return std::tie(o.ability, o.range, o.req_attr, o.exc_attr, o.req_plane, o.exc_plane, o.visible, o.not_types);
    }
    static auto fields(CameraRequest& o) { return std::tie(o.x, o.y, o.seq); }
    static auto fields(GroupLoop& o) { return std::tie(o.units, o.at, o.depth, o.fn); }
    static auto fields(BankStoreValue& o) { return std::tie(o.type, o.i, o.s, o.x, o.y); }
    static auto fields(BankStore& o) { return std::tie(o.name, o.player, o.exists, o.sections); }
    static auto fields(SpeakerRef& o) { return std::tie(o.unit, o.model, o.animation); }
    static auto fields(Transmission& o) { return std::tie(o.end_tick, o.start_tick, o.speaker, o.text, o.portrait); }
    static auto fields(MissionPing& o) {
        return std::tie(o.model, o.players, o.x, o.y, o.unit, o.scale, o.r, o.g, o.b, o.visible, o.end_tick);
    }
    static auto fields(MissionPings& o) { return std::tie(o.items_, o.last_); }
    static auto fields(Objective& o) { return std::tie(o.name, o.description, o.state, o.primary, o.shown, o.destroyed); }
    static auto fields(VictoryPanel& o) {
        return std::tie(o.shown, o.credits, o.text, o.stats, o.tracked, o.achievements);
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
    std::map<std::uint32_t, std::vector<GroupLoop>> loops;
    for (const auto& [id, v] : loops_) {
        const script::Thread* t = const_cast<script::Vm&>(rt_.vm()).thread(id);
        if (t && !v.empty()) loops.emplace(id, v);
    }
    StateAccess::put(w, loops);
    StateAccess::put(w, beh_refs_);
    out = w.finish(script::StateKind::Mission, script::program_hash(rt_.vm().program()));
    return true;
}

bool MissionScript::restore_state(const std::vector<std::uint8_t>& in, std::string& error) {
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
    for (const PendingWave& p : std::get<std::vector<PendingWave>>(values))
        for (std::int64_t h : p.w.units)
            if (h < 1 || h > units) r.reject();
    for (const auto& [name, ref] : behaviors)
        if (ref != sim::kNoEffect && (ref < 0 || std::size_t(ref) >= world_.effect_count())) r.reject();
    if (!r.at_end()) {
        error = "mission state is damaged";
        return false;
    }
    rt_.adopt(std::move(runtime));
    own = std::move(values);
    loops_ = std::move(loops);
    beh_refs_ = std::move(behaviors);
    return true;
}

}

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

using Spot = std::pair<sim::Fixed, sim::Fixed>;

constexpr sim::Fixed kOldReach = sim::Fixed::from_int(6);
constexpr sim::Fixed kWaitReach = sim::Fixed::from_int(25);
constexpr sim::Fixed kLastReach = sim::Fixed::from_int(4);

bool posts_old() {
    static const bool old = native_switch("OMC_WAVE_POSTS_OLD");
    return old;
}

bool stages_old() {
    static const bool old = native_switch("OMC_WAVE_LAST_STAGE_OLD");
    return old;
}

std::int64_t raw_dist2(sim::Fixed x, sim::Fixed y, const Spot& at) {
    const std::int64_t dx = std::int64_t(x.raw()) - at.first.raw(), dy = std::int64_t(y.raw()) - at.second.raw();
    return dx * dx + dy * dy;
}

bool within(const sim::Unit& u, const Spot& at, sim::Fixed reach) {
    return raw_dist2(u.x, u.y, at) <= std::int64_t(reach.raw()) * reach.raw();
}

bool worker_busy(const sim::World& world, const sim::Unit& u) {
    if (!u.is_worker) return false;
    if (world.worker_committed(u.id)) return true;
    return !u.orders.empty() && (u.orders.front().type == sim::OrderType::Gather || u.orders.front().type == sim::OrderType::Repair);
}

}

int nearest_town(const AiSettings& s, sim::Fixed x, sim::Fixed y) {
    int slot = -1;
    std::int64_t best = 0;
    for (const auto& [k, at] : s.towns) {
        const std::int64_t d = raw_dist2(x, y, at);
        if (slot >= 0 && d >= best) continue;
        slot = k;
        best = d;
    }
    return slot;
}

void MissionScript::bind_wave_members() {
    script::Vm& vm = rt_.vm();
    vm.bind_since(script::kRunVersion, "AISetBullyAttackWavePercent", [this](NativeCall& c) {
        ai_settings_[int(c.i(1))].guard_percent = int(std::clamp<std::int64_t>(c.i(0), 0, 100));
        return Value{};
    });
    if (native_switch("OMC_WAVE_NEAR_TOWN_OLD")) return;
    vm.bind_since(script::kRunVersion, "AINearestTownLimitWaveGather", [this](NativeCall& c) {
        ai_settings_[int(c.i(0))].near_town_only = c.b(1);
        return Value{};
    });
}

MissionScript::GuardKind MissionScript::guard_kind(std::int64_t handle) const {
    static const bool all_placed = native_switch("OMC_WAVE_GUARD_LIST_OLD");
    const int player = script_player(world_.units()[std::size_t(handle - 1)].player);
    for (const RebuildMark& m : rebuild_)
        if (m.unit == handle && m.player == player) return m.more.useable ? GuardKind::Useable : GuardKind::Fixed;
    if (rebuilt_units_.count(handle)) return GuardKind::Useable;
    if (!all_placed) return GuardKind::None;
    const auto known = ai_settings_.find(player);
    if (known != ai_settings_.end() && known->second.left_posts.count(handle)) return GuardKind::None;
    const bool placed = std::any_of(placed_to_world_.begin(), placed_to_world_.end(), [&](const auto& e) { return unit_handle(e.second) == handle; });
    return placed ? GuardKind::Useable : GuardKind::None;
}

void MissionScript::take_for_wave(LiveWave& w, std::int64_t handle, const std::string& type) {
    const bool guard = !posts_old() && guard_kind(handle) != GuardKind::None;
    join_wave(w, handle);
    if (guard) {
        for (RebuildMark& m : rebuild_)
            if (m.unit == handle && !GuardPosts::old()) GuardPosts::check(*this, m);
        rebuilt_units_.erase(handle);
        ai_settings_[w.player].left_posts.insert(handle);
    }
    w.picked[handle] = type;
    if (gather_call(w, handle)) send_to_gathering(w, handle);
}

std::vector<std::int64_t> MissionScript::wave_candidates(const LiveWave& w, const std::string& type, WaveStage stage, bool guards) const {
    static const bool guards_march = native_switch("OMC_WAVE_GUARDS_OLD");
    static const bool takes_suicide = native_switch("OMC_WAVE_TAKES_SUICIDE_OLD");
    static const bool by_number = native_switch("OMC_WAVE_NEAREST_OLD");
    const auto settings = ai_settings_.find(w.player);
    const bool one_town = w.gathers && settings != ai_settings_.end() && settings->second.near_town_only && !settings->second.towns.empty();
    const int town = one_town ? nearest_town(settings->second, w.gather.first, w.gather.second) : -1;
    std::set<std::int64_t> left_out;
    if (posts_old() && !guards_march && stage != WaveStage::Last && campaign_ai_.count(w.player))
        for (const auto& entry : placed_to_world_) left_out.insert(unit_handle(entry.second));
    std::vector<std::pair<std::int64_t, std::int64_t>> found;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!(i < types_.size() && types_[i] == type) && u.catalog_id != type) continue;
        const std::int64_t h = unit_handle(i);
        if (!wave_can_use(w.player, i, !posts_old()) || (!takes_suicide && natives_.suicide.count(h)) || left_out.count(h)) continue;
        if (!posts_old()) {
            const GuardKind kind = guard_kind(h);
            if (kind == GuardKind::Fixed || (kind == GuardKind::Useable) != guards) continue;
            if (stage == WaveStage::Sent && worker_busy(world_, u)) continue;
        }
        if (town >= 0 && nearest_town(settings->second, u.x, u.y) != town) continue;
        found.push_back({by_number || !w.gathers ? 0 : raw_dist2(u.x, u.y, w.gather), h});
    }
    std::sort(found.begin(), found.end());
    std::vector<std::int64_t> out;
    for (const auto& entry : found) out.push_back(entry.second);
    return out;
}

void MissionScript::pick_for_wave(LiveWave& w, WaveStage stage) {
    const auto settings = ai_settings_.find(w.player);
    const int percent = settings == ai_settings_.end() ? 0 : settings->second.guard_percent;
    for (auto& [type, n] : w.need) {
        const auto take = [&](bool guards, int most) {
            if (most <= 0) return;
            for (const std::int64_t h : wave_candidates(w, type, stage, guards)) {
                if (most-- <= 0) return;
                take_for_wave(w, h, type);
                --n;
            }
        };
        take(false, n);
        if (posts_old()) continue;
        if (stage == WaveStage::Sent) take(true, n * percent / 100);
        if (stage == WaveStage::Last) take(true, n);
    }
}

bool MissionScript::gather_call(const LiveWave& w, std::int64_t handle) const {
    if (stages_old()) return true;
    const sim::Fixed reach = w.gather_early ? kLastReach : kWaitReach;
    return !within(world_.units()[std::size_t(handle - 1)], w.gather, reach);
}

void MissionScript::keep_gathering(const LiveWave& w) {
    static const bool takes_busy = native_switch("OMC_WAVE_TAKES_BUSY_OLD");
    if (!w.gathers || takes_busy) return;
    for (const std::int64_t h : w.units) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        const bool rests = u.orders.empty() && u.arrived && u.arrive_x == w.gather.first && u.arrive_y == w.gather.second;
        if (rests || !(stages_old() ? !within(u, w.gather, kOldReach) : gather_call(w, h))) continue;
        const bool under_way = !u.orders.empty() && u.orders.front().tx == w.gather.first && u.orders.front().ty == w.gather.second;
        const bool all_come = !stages_old() && w.gather_early;
        if (u.orders.empty() || (all_come && !under_way)) send_to_gathering(w, h);
    }
}

bool MissionScript::wave_gathered(const LiveWave& w) const {
    for (const auto& entry : w.need)
        if (entry.second > 0) return false;
    if (!w.gathers || w.gather_early) return true;
    return std::all_of(w.units.begin(), w.units.end(), [&](std::int64_t h) {
        return within(world_.units()[std::size_t(h - 1)], w.gather, stages_old() ? kOldReach : kWaitReach);
    });
}

bool MissionScript::wave_grows(const LiveWave& w) const {
    static const bool old = native_switch("OMC_WAVE_LEAVES_SHORT_OLD");
    if (old) return false;
    const int owner = world_player(w.player);
    if (cat_)
        for (const auto& [type, n] : w.need)
            if (n > 0 && !wave_makers(owner, type).empty()) return true;
    return w.gathers && std::any_of(w.units.begin(), w.units.end(), [&](std::int64_t h) {
        return !within(world_.units()[std::size_t(h - 1)], w.gather, stages_old() ? kOldReach : kWaitReach);
    });
}

bool MissionScript::wave_is_hit(const LiveWave& w) const {
    static const bool old = native_switch("OMC_WAVE_HIT_LEAVES_OLD");
    if (old || !w.gathers || std::any_of(w.need.begin(), w.need.end(), [](const auto& e) { return e.second > 0; })) return false;
    return std::any_of(w.units.begin(), w.units.end(), [&](std::int64_t h) {
        return town_hits_.count(h) && within(world_.units()[std::size_t(h - 1)], w.gather, kLastReach);
    });
}

void MissionScript::fill_wave(LiveWave& w) {
    if (!posts_old()) pick_for_wave(w, WaveStage::Last);
}

bool MissionScript::by_gathering(const LiveWave& w, std::int64_t handle) const {
    return !stages_old() && w.gathers && w.deadline > rt_.vm().now() && !within(world_.units()[std::size_t(handle - 1)], w.gather, kLastReach);
}

bool MissionScript::late_training_old() const {
    static const bool old = native_switch("OMC_WAVE_LATE_TRAINING_OLD");
    return old;
}

void MissionScript::cancel_late_training() {
    if (late_training_old()) return;
    std::map<std::pair<int, std::string>, std::int64_t> left;
    for (const LiveWave& w : live_waves_) {
        if (w.sent) continue;
        const std::int64_t time = w.deadline - rt_.vm().now();
        for (const auto& [type, n] : w.need) {
            if (n <= 0) continue;
            const auto [it, fresh] = left.try_emplace({w.player, type}, time);
            if (!fresh) it->second = std::max(it->second, time);
        }
    }
    if (left.empty()) return;
    const std::vector<sim::QueuedUnit> queued = sim::ScriptAccess::queued_units(world_);
    for (auto q = queued.rbegin(); q != queued.rend(); ++q) {
        const auto limit = left.find({script_player(q->player), q->type});
        if (limit == left.end() || q->ticks <= limit->second) continue;
        const std::int64_t producer = unit_handle(q->producer);
        if (std::any_of(rebuild_.begin(), rebuild_.end(), [&](const RebuildMark& m) {
                return m.state == std::uint8_t(RebuildState::Ordered) && m.agent == producer && m.type == q->type;
            }))
            continue;
        sim::ScriptAccess::cancel_queued(world_, q->at);
        rt_.log("wave_training_cancelled", q->type + " p" + std::to_string(limit->first.first));
    }
}

bool MissionScript::escort_over(const LiveWave& w) const {
    static const bool old = native_switch("OMC_WAVE_DISSOLVE_OLD");
    if (old || w.keep_alive || !campaign_ai(w.player)) return false;
    return w.goal == std::uint8_t(WaveGoal::Group) &&
           std::none_of(w.group.begin(), w.group.end(), [this](std::int64_t h) {
               return h >= 1 && std::size_t(h) <= world_.units().size() && world_.units()[std::size_t(h - 1)].alive;
           });
}

static bool escorts_named_old() {
    static const bool old = native_switch("OMC_WAVE_ESCORT_NAMED_OLD");
    return old;
}

void MissionScript::end_escort_waves() {
    if (escorts_named_old()) return;
    for (std::size_t k = 0; k < live_waves_.size();) {
        const LiveWave& w = live_waves_[k];
        if (!w.sent || !escort_over(w)) {
            ++k;
            continue;
        }
        for (const std::int64_t h : w.units) in_wave_.erase(h);
        live_waves_.erase(live_waves_.begin() + std::ptrdiff_t(k));
    }
}

bool MissionScript::wave_over(const LiveWave& w) const {
    static const bool old = native_switch("OMC_WAVE_DISSOLVE_OLD");
    if (w.units.empty() || (escorts_named_old() && escort_over(w))) return true;
    if (old || w.keep_alive || !campaign_ai(w.player) || w.goal == std::uint8_t(WaveGoal::Group)) return false;
    return std::none_of(w.units.begin(), w.units.end(), [this](std::int64_t h) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        return u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0 || u.has_burrowed_wpn || world_.hosts_interceptors(u.id);
    });
}

}

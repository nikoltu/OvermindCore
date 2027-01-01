#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/economy.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

constexpr int kRebuildDefaultUnit = 0;
constexpr int kRebuildDefaultStructure = 0;
constexpr int kRebuildAlways = 14;
constexpr std::int64_t kRetryTicks = 5 * script::Vm::kTicksPerSecond;
constexpr sim::Fixed kThreatReach = sim::Fixed::from_int(9);

bool rebuild_old() {
    static const bool old = std::getenv("OMC_AI_REBUILD_OLD") != nullptr;
    return old;
}

std::int64_t raw_dist2(const sim::Unit& u, sim::Fixed x, sim::Fixed y) {
    const std::int64_t dx = std::int64_t(u.x.raw()) - x.raw(), dy = std::int64_t(u.y.raw()) - y.raw();
    return dx * dx + dy * dy;
}

}

void MissionScript::record_rebuild(const formats::PlacedUnit& pu, std::uint32_t id) {
    if (rebuild_old() || pu.player <= 0) return;
    const sim::Unit& u = world_.units()[id];
    RebuildMark m;
    m.structure = (u.attributes & sim::kAttrStructure) != 0;
    if (!GuardPosts::old()) {
        if (u.is_worker) return;
        m.type = pu.unit_type;
        m.player = pu.player;
        m.x = u.x;
        m.y = u.y;
        m.unit = unit_handle(id);
        m.more.useable = !pu.static_guard;
        m.more.given = pu.rebuild >= 0;
        m.more.count = std::max(pu.rebuild, 0);
        rebuild_.push_back(std::move(m));
        return;
    }
    m.left = pu.rebuild >= 0 ? pu.rebuild : m.structure ? kRebuildDefaultStructure : kRebuildDefaultUnit;
    if (m.left == 0) return;
    m.type = pu.unit_type;
    m.player = pu.player;
    m.x = u.x;
    m.y = u.y;
    m.unit = unit_handle(id);
    rebuild_.push_back(std::move(m));
}

void MissionScript::note_rebuild_death(std::int64_t handle) {
    rebuilt_units_.erase(handle);
    const auto it = std::find_if(rebuild_.begin(), rebuild_.end(), [handle](const RebuildMark& m) { return m.unit == handle; });
    if (it == rebuild_.end()) return;
    const bool became_building = std::any_of(rebuild_.begin(), rebuild_.end(), [&](const RebuildMark& m) {
        return m.structure && m.state == std::uint8_t(RebuildState::Ordered) && m.agent == handle && rebuilt_at_site(m) != 0;
    });
    const sim::Unit& dead = world_.units()[std::size_t(handle - 1)];
    const bool again = it->left > 0 && (GuardPosts::old() ? campaign_ai(it->player) : GuardPosts::keeps(*this, it->player)) && script_player(dead.player) == it->player && !became_building;
    it->unit = 0;
    it->state = std::uint8_t(again ? RebuildState::Waiting : RebuildState::Over);
    it->retry = rt_.vm().now();
}

void MissionScript::note_rebuild_trained(const std::vector<sim::TapCreated>& made) {
    if (rebuild_.empty() || rebuild_old()) return;
    for (const sim::TapCreated& t : made) {
        if (t.by != sim::TapCreated::By::Train || t.unit >= world_.units().size()) continue;
        const std::string& type = world_.units()[t.unit].catalog_id;
        const std::int64_t producer = unit_handle(t.creator);
        const auto it = std::find_if(rebuild_.begin(), rebuild_.end(), [&](const RebuildMark& m) {
            return !m.structure && m.state == std::uint8_t(RebuildState::Ordered) && m.agent == producer && m.type == type;
        });
        if (it != rebuild_.end()) bind_rebuilt(*it, unit_handle(t.unit));
    }
}

void MissionScript::bind_rebuilt(RebuildMark& m, std::int64_t handle) {
    m.unit = handle;
    m.agent = 0;
    m.state = std::uint8_t(m.structure ? RebuildState::Standing : RebuildState::Called);
    rebuilt_units_.insert(handle);
}

std::int64_t MissionScript::rebuilt_at_site(const RebuildMark& m) const {
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (u.alive && u.x == m.x && u.y == m.y && u.catalog_id == m.type && script_player(u.player) == m.player) return unit_handle(i);
    }
    return 0;
}

bool MissionScript::rebuild_under_way(const RebuildMark& m) const {
    const std::uint32_t agent = std::uint32_t(m.agent - 1);
    if (m.structure) return world_.has_worker_build(agent);
    std::unordered_map<std::string, int> queued;
    world_.pending_at_producer(agent, queued);
    const auto it = queued.find(m.type);
    return it != queued.end() && it->second > 0;
}

bool MissionScript::rebuild_place_threatened(const RebuildMark& m) const {
    const std::int64_t reach = std::int64_t(kThreatReach.raw()) * kThreatReach.raw();
    return std::any_of(world_.units().begin(), world_.units().end(), [&](const sim::Unit& u) {
        return u.alive && !u.hidden && !u.loaded && script_player(u.player) > 0 && !world_.are_allied(u.player, world_player(m.player)) &&
               !world_.out_of_weapons(u) && raw_dist2(u, m.x, m.y) <= reach;
    });
}

bool MissionScript::order_building(RebuildMark& m) {
    const app::PlayerCatalogScope view(natives_.player_catalogs, cat_, world_, world_player(m.player));
    const int wp = world_player(m.player);
    std::map<std::string, std::optional<data::BuildProduct>> known;
    const auto product_of = [&](const std::string& worker) -> const std::optional<data::BuildProduct>& {
        const auto [it, fresh] = known.try_emplace(worker);
        if (fresh)
            for (const data::BuildProduct& p : cat_->unit_build_products(worker))
                if (p.unit == m.type && !p.instant_placement) {
                    it->second = p;
                    break;
                }
        return it->second;
    };
    std::uint32_t worker = sim::kNoTarget;
    std::int64_t best = 0;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!u.alive || !u.is_worker || u.player != wp || u.hidden || u.loaded || u.constructing) continue;
        if (!u.orders.empty() && u.orders.front().type != sim::OrderType::Gather) continue;
        const std::int64_t h = unit_handle(i);
        if (in_wave_.count(h) || natives_.script_controlled.count(h) || world_.worker_committed(i)) continue;
        const std::int64_t d = raw_dist2(u, m.x, m.y);
        if ((worker != sim::kNoTarget && d >= best) || !product_of(u.catalog_id)) continue;
        worker = i;
        best = d;
    }
    if (worker == sim::kNoTarget) return false;
    const std::string builder = world_.units()[worker].catalog_id;
    const data::BuildProduct& product = *product_of(builder);
    const data::UnitCost cost = data::build_charge(*cat_, m.type, builder, product.ability);
    if (world_.player(wp).minerals < cost.minerals || world_.player(wp).gas < cost.gas) return false;
    sim::Unit proto = app::make_unit(*cat_, m.type, wp);
    proto.speed = sim::Fixed();
    if (!world_.issue_worker_build(worker, m.x, m.y, proto, cost.minerals, cost.gas, sim::Fixed::from_double(product.time),
                                   sim::Fixed::from_int(2), app::worker_build_verb(*cat_, builder)))
        return false;
    m.agent = unit_handle(worker);
    return true;
}

bool MissionScript::order_training(std::size_t at) {
    const RebuildMark wanted = rebuild_[at];
    std::uint32_t producer = sim::kNoTarget;
    const int queued = train_for_wave(wanted.player, wanted.type, 1, &producer, -1, &wanted);
    if (queued <= 0) return false;
    rebuild_[at].agent = unit_handle(producer);
    const std::size_t known = rebuild_.size();
    std::size_t next = 0;
    for (int k = 1; k < queued; ++k) {
        while (next < known && (next == at || rebuild_[next].structure || rebuild_[next].state != std::uint8_t(RebuildState::Waiting) ||
                                rebuild_[next].player != wanted.player || rebuild_[next].type != wanted.type ||
                                !rebuild_[next].more.enabled || (GuardPosts::old() && rebuild_place_threatened(rebuild_[next]))))
            ++next;
        if (next < known) {
            RebuildMark& other = rebuild_[next];
            other.agent = unit_handle(producer);
            other.state = std::uint8_t(RebuildState::Ordered);
            GuardPosts::use_one(other);
            continue;
        }
        RebuildMark more = wanted;
        more.agent = unit_handle(producer);
        more.state = std::uint8_t(RebuildState::Ordered);
        more.left = 0;
        more.more = {};
        more.more.given = true;
        rebuild_.push_back(std::move(more));
    }
    return true;
}

bool MissionScript::order_rebuild(std::size_t at) {
    if (!cat_ || !cat_->find("CUnit", rebuild_[at].type)) return false;
    if ((GuardPosts::old() || rebuild_[at].structure) && rebuild_place_threatened(rebuild_[at])) return false;
    if (!(rebuild_[at].structure ? order_building(rebuild_[at]) : order_training(at))) return false;
    RebuildMark& m = rebuild_[at];
    m.state = std::uint8_t(RebuildState::Ordered);
    GuardPosts::use_one(m);
    rt_.log("rebuild", m.type + " p" + std::to_string(m.player) + " left " + std::to_string(m.left));
    return true;
}

void MissionScript::step_rebuild() {
    if (!rebuild_old() && !GuardPosts::old() && !rebuild_.empty()) GuardPosts::step(*this);
    if (rebuild_.empty() || campaign_ai_.empty() || rebuild_old() || !world_.event_tap()) return;
    const std::int64_t now = rt_.vm().now();
    for (std::size_t k = 0; k < rebuild_.size(); ++k) {
        RebuildMark& m = rebuild_[k];
        if (m.state == std::uint8_t(RebuildState::Ordered) && !rebuild_under_way(m)) {
            if (const std::int64_t h = m.structure ? rebuilt_at_site(m) : 0) {
                bind_rebuilt(m, h);
            } else {
                m.agent = 0;
                if (m.structure && m.left != kRebuildAlways) {
                    ++m.left;
                    --m.more.used;
                }
                m.state = std::uint8_t(m.left > 0 ? RebuildState::Waiting : RebuildState::Over);
                m.retry = now + (GuardPosts::old() || m.structure ? 1 : 2) * kRetryTicks;
            }
        }
        if (natives_.ai_time_paused || !campaign_ai(m.player) || !m.more.enabled) continue;
        if (!GuardPosts::old() && (m.state != std::uint8_t(RebuildState::Waiting) || now % (2 * script::Vm::kTicksPerSecond) != 0)) continue;
        if (m.state == std::uint8_t(RebuildState::Called)) {
            if (wave_order(m.unit, sim::OrderType::Move, m.x, m.y, false)) m.state = std::uint8_t(RebuildState::Standing);
        } else if (m.state == std::uint8_t(RebuildState::Waiting) && now >= m.retry && !order_rebuild(k)) {
            rebuild_[k].retry = now + (GuardPosts::old() || (rebuild_[k].structure && rebuild_place_threatened(rebuild_[k])) ? 1 : 2) * kRetryTicks;
        }
    }
}

void MissionScript::leave_out_rebuilt(int player, std::unordered_map<std::string, int>& due) const {
    for (const RebuildMark& m : rebuild_) {
        if (m.structure || m.player != player || m.state != std::uint8_t(RebuildState::Ordered)) continue;
        if (const auto it = due.find(m.type); it != due.end() && it->second > 0) --it->second;
    }
}

}

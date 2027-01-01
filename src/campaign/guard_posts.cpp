#include <algorithm>
#include <cstdlib>
#include <set>
#include <tuple>

#include "omc/rules/spawn.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/production.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

using State = std::uint8_t;
using script::NativeCall;
using script::Value;

constexpr int kAlways = 14, kLastSeat = 14;
constexpr std::int32_t kUserSeat = 1, kComputerSeat = 2;
constexpr std::int64_t kCheckTicks = 2 * script::Vm::kTicksPerSecond;
constexpr int kStray = 4, kFightStray = 20, kArrived = 2;

std::int64_t far2(const sim::Unit& u, const RebuildMark& m) {
    const std::int64_t dx = std::int64_t(u.x.raw()) - m.x.raw(), dy = std::int64_t(u.y.raw()) - m.y.raw();
    return dx * dx + dy * dy;
}

std::int64_t cells2(int cells) {
    const std::int64_t raw = sim::Fixed::from_int(cells).raw();
    return raw * raw;
}

bool turns_into(const data::Catalog& cat, const std::string& form, const std::string& type) {
    static const bool old = std::getenv("OMC_POST_FORMS_OLD") != nullptr;
    std::set<std::string> seen{form};
    std::vector<std::string> open{form};
    while (!open.empty()) {
        const std::string at = open.back();
        open.pop_back();
        for (const std::string& ability : cat.array_links("CUnit", at, "AbilArray")) {
            const auto spec = ability.empty() ? std::nullopt : cat.morph_spec(ability);
            if (!spec) continue;
            if (spec->target == type) return true;
            if (!old && seen.insert(spec->target).second) open.push_back(spec->target);
        }
    }
    return false;
}

}

bool GuardPosts::old() {
    static const bool old = std::getenv("OMC_POST_REFILL_OLD") != nullptr;
    return old;
}

bool GuardPosts::keeps(const MissionScript& m, int player) {
    if (player < 1 || player > kLastSeat) return false;
    const std::int32_t control = m.player_control_[std::size_t(player)];
    return control == kComputerSeat || (control < 0 && player != kUserSeat);
}

bool GuardPosts::producible(MissionScript& m, const std::string& type) {
    if (!m.cat_) return false;
    if (!m.guard_makers_) {
        m.guard_makers_ = std::make_shared<data::Production>();
        m.guard_makers_->build(*m.cat_);
        m.guard_makers_->follow_forms(*m.cat_);
    }
    static const bool any_way = std::getenv("OMC_POST_MORPH_OLD") != nullptr;
    return any_way ? !m.guard_makers_->producers_of(type).empty() : m.guard_makers_->comes_about(type);
}

int GuardPosts::default_count(const MissionScript& m, const RebuildMark& mark) {
    if (const auto p = m.guard_counts_.specific.find(mark.player); p != m.guard_counts_.specific.end())
        if (const auto t = p->second.find(mark.type); t != p->second.end()) return t->second;
    if (const auto p = m.guard_counts_.general.find(mark.player); p != m.guard_counts_.general.end())
        if (const auto t = p->second.find(mark.structure); t != p->second.end()) return t->second;
    int count = 0;
    const std::string field = mark.structure ? "DefaultRebuildStructure" : "DefaultRebuildUnit";
    for (const core::XmlNode& n : m.cat_->resolved("CGame", "Dflt")) {
        const std::string* at = n.name == "DifficultyLevels" ? n.attr("index") : nullptr;
        if (!at || std::atoi(at->c_str()) != m.difficulty_) continue;
        if (const std::string* v = n.attr(field)) count = std::atoi(v->c_str());
        for (const core::XmlNode& c : n.children)
            if (c.name == field) count = std::atoi(c.attr_or("value", "0").c_str());
    }
    return count;
}

void GuardPosts::recount(const MissionScript& m, RebuildMark& mark) {
    if (!mark.more.given) mark.more.count = default_count(m, mark);
    mark.left = mark.more.count >= kAlways ? kAlways : std::max(0, mark.more.count - mark.more.used);
    if (mark.left > 0 && mark.unit == 0 && mark.state == State(MissionScript::RebuildState::Over)) mark.state = State(MissionScript::RebuildState::Waiting);
    if (mark.left == 0 && !mark.more.added && mark.state == State(MissionScript::RebuildState::Waiting)) mark.state = State(MissionScript::RebuildState::Over);
}

void GuardPosts::settle(MissionScript& m) {
    if (old() || m.rebuild_.empty()) return;
    for (RebuildMark& k : m.rebuild_) k.player = m.script_player(m.world_.units()[std::size_t(k.unit - 1)].player);
    const auto none = [&](const RebuildMark& k) { return !keeps(m, k.player) || !producible(m, k.type); };
    m.rebuild_.erase(std::remove_if(m.rebuild_.begin(), m.rebuild_.end(), none), m.rebuild_.end());
    for (RebuildMark& k : m.rebuild_) recount(m, k);
}

void GuardPosts::use_one(RebuildMark& mark) {
    if (std::exchange(mark.more.added, false)) return;
    if (mark.left != kAlways && mark.left > 0) --mark.left;
    ++mark.more.used;
}

bool GuardPosts::fits(const MissionScript& m, const std::string& form, const std::string& type) {
    return form == type || turns_into(*m.cat_, form, type);
}

bool GuardPosts::lost(const MissionScript& m, const RebuildMark& mark) {
    const sim::Unit& u = m.world_.units()[std::size_t(mark.unit - 1)];
    return !u.alive || m.script_player(u.player) != mark.player || m.natives_.suicide.count(mark.unit) || m.in_wave_.count(mark.unit) ||
           !fits(m, u.catalog_id, mark.type);
}

bool GuardPosts::walk(MissionScript& m, const RebuildMark& mark) {
    const sim::Unit& u = m.world_.units()[std::size_t(mark.unit - 1)];
    if (u.hidden || u.loaded) return false;
    sim::Order o;
    o.type = sim::OrderType::AttackMove;
    o.tx = mark.x;
    o.ty = mark.y;
    if (!m.world_.issue(u.id, o, false, true, true)) return false;
    o.type = sim::OrderType::Move;
    o.lone = true;
    return m.world_.issue(u.id, o, true, true, true);
}

void GuardPosts::check(MissionScript& m, RebuildMark& mark) {
    if (lost(m, mark)) {
        m.rebuilt_units_.erase(mark.unit);
        mark.unit = 0;
        mark.state = State(mark.left > 0 ? MissionScript::RebuildState::Waiting : MissionScript::RebuildState::Over);
        mark.retry = m.rt_.vm().now();
        return;
    }
    const sim::Unit& u = m.world_.units()[std::size_t(mark.unit - 1)];
    if (mark.structure || m.natives_.script_controlled.count(mark.unit)) return;
    const std::int64_t d = far2(u, mark);
    const bool called = mark.state == State(MissionScript::RebuildState::Called), fights = m.unit_fights(u);
    if (called && d <= cells2(kArrived)) mark.state = State(MissionScript::RebuildState::Standing);
    if (d <= cells2(called ? kArrived : fights ? kFightStray : kStray) || (called && fights)) return;
    if (!u.orders.empty() || u.script_paused || u.hidden || u.loaded || u.burrowed || u.speed.raw() <= 0 || m.town_calls_.count(mark.unit)) return;
    walk(m, mark);
}

bool GuardPosts::free_unit(const MissionScript& m, std::uint32_t id) {
    const sim::Unit& u = m.world_.units()[id];
    const std::int64_t h = m.unit_handle(id);
    return u.alive && !u.hidden && !u.loaded && !u.constructing && !u.burrowed && !u.script_paused && !m.in_wave_.count(h) && !m.natives_.script_controlled.count(h) &&
           !m.natives_.suicide.count(h) && !m.town_calls_.count(h) && (u.orders.empty() || u.orders.front().type == sim::OrderType::Gather) && !m.unit_fights(u);
}

void GuardPosts::claim_free(MissionScript& m) {
    std::set<std::string> wanted;
    std::set<std::int64_t> holders;
    const auto waits = [&](const RebuildMark& k) { return k.more.enabled && k.state == State(MissionScript::RebuildState::Waiting); };
    for (const RebuildMark& k : m.rebuild_) {
        if (k.unit != 0) holders.insert(k.unit);
        if (waits(k)) wanted.insert(k.type);
    }
    if (wanted.empty()) return;
    std::vector<std::tuple<std::int64_t, std::size_t, std::uint32_t>> pairs;
    for (std::uint32_t i = 0; i < m.world_.units().size(); ++i) {
        const sim::Unit& u = m.world_.units()[i];
        if (!wanted.count(u.catalog_id) || holders.count(m.unit_handle(i)) || !free_unit(m, i)) continue;
        for (std::size_t k = 0; k < m.rebuild_.size(); ++k) {
            const RebuildMark& post = m.rebuild_[k];
            if (!waits(post) || post.type != u.catalog_id || post.player != m.script_player(u.player)) continue;
            const std::int64_t d = far2(u, post);
            if (post.structure ? d <= cells2(kArrived) : u.speed.raw() > 0) pairs.emplace_back(d, k, i);
        }
    }
    std::sort(pairs.begin(), pairs.end());
    for (const auto& [d, k, i] : pairs) {
        RebuildMark& post = m.rebuild_[k];
        if (!waits(post) || !holders.insert(m.unit_handle(i)).second) continue;
        use_one(post);
        post.unit = m.unit_handle(i);
        post.state = State(post.structure ? MissionScript::RebuildState::Standing : MissionScript::RebuildState::Called);
        m.rt_.log("post", post.type + "#" + std::to_string(post.unit) + " p" + std::to_string(post.player) + " left " + std::to_string(post.left));
        if (!post.structure) walk(m, post);
    }
}

void GuardPosts::step(MissionScript& m) {
    if (m.natives_.ai_time_paused || m.rt_.vm().now() % kCheckTicks != 0) return;
    for (RebuildMark& mark : m.rebuild_)
        if (mark.more.enabled && mark.unit != 0 && keeps(m, mark.player)) check(m, mark);
    claim_free(m);
}

void GuardPosts::drop_job(MissionScript& m, RebuildMark& mark) {
    if (mark.state != State(MissionScript::RebuildState::Ordered)) return;
    if (!mark.structure) {
        const std::uint32_t maker = std::uint32_t(mark.agent - 1);
        const auto queue = m.world_.queue_view(maker);
        for (std::size_t k = queue.size(); k-- > 0;)
            if (queue[k].catalog_id == mark.type && m.world_.cancel_train_slot(maker, int(k))) break;
    }
    mark.agent = 0;
    mark.state = State(MissionScript::RebuildState::Waiting);
    static const bool kFirstFillOld = std::getenv("OMC_POST_FIRST_FILL_OLD") != nullptr;
    if (mark.more.used > 0) --mark.more.used;
    else if (!kFirstFillOld) mark.more.added = true;
    recount(m, mark);
}

bool GuardPosts::static_guard(const MissionScript& m, std::int64_t handle) {
    return std::any_of(m.rebuild_.begin(), m.rebuild_.end(), [&](const RebuildMark& k) { return k.unit == handle && !k.more.useable; });
}

void GuardPosts::bind(MissionScript& m) {
    script::Vm& vm = m.rt_.vm();
    const auto in_region = [&m](int player, std::int64_t region, const auto& act) {
        const RegionObj* r = m.rt_.vm().as<RegionObj>(region);
        if (!r) return;
        for (RebuildMark& k : m.rebuild_)
            if (k.player == player && (r->entire_map || r->region.contains(float(k.x.to_double()), float(k.y.to_double())))) act(k);
    };
    const auto recount_all = [&m](int player) {
        for (RebuildMark& k : m.rebuild_)
            if (k.player == player) recount(m, k);
    };
    vm.bind_since(script::kRunVersion, "AIAddBully", [&m](NativeCall& c) {
        const int player = int(c.i(0));
        const std::string type = c.s(1);
        const script::PointObj* p = m.rt_.vm().as<script::PointObj>(c.i(2));
        if (!p || !keeps(m, player) || !producible(m, type)) return Value{};
        RebuildMark k;
        k.type = type;
        k.player = player;
        k.structure = (app::make_unit(*m.cat_, type, player).attributes & sim::kAttrStructure) != 0;
        k.x = sim::Fixed::from_double(p->x);
        k.y = sim::Fixed::from_double(p->y);
        k.state = State(MissionScript::RebuildState::Waiting);
        k.more.added = k.more.given = true;
        k.more.count = std::max(0, int(c.i(3)));
        recount(m, k);
        m.rebuild_.push_back(std::move(k));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetGeneralRebuildCount", [&m, recount_all](NativeCall& c) {
        m.guard_counts_.general[int(c.i(2))][c.b(1)] = int(c.i(0));
        recount_all(int(c.i(2)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetSpecificRebuildCount", [&m, recount_all](NativeCall& c) {
        m.guard_counts_.specific[int(c.i(2))][c.s(1)] = int(c.i(0));
        recount_all(int(c.i(2)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AIResetBullyRebuildCountsInRegion", [&m, in_region](NativeCall& c) {
        in_region(int(c.i(0)), c.i(1), [&m](RebuildMark& k) {
            k.more.used = 0;
            recount(m, k);
        });
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AIToggleBulliesInRegion", [&m, in_region](NativeCall& c) {
        in_region(int(c.i(0)), c.i(1), [&m, on = c.b(2)](RebuildMark& k) {
            k.more.enabled = on;
            if (!on) drop_job(m, k);
        });
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AIClearAllBullies", [&m](NativeCall& c) {
        for (RebuildMark& k : m.rebuild_) {
            if (k.player != int(c.i(0))) continue;
            drop_job(m, k);
            m.rebuilt_units_.erase(k.unit);
        }
        m.rebuild_.erase(std::remove_if(m.rebuild_.begin(), m.rebuild_.end(), [&](const RebuildMark& k) { return k.player == int(c.i(0)); }), m.rebuild_.end());
        return Value{};
    });
}

}

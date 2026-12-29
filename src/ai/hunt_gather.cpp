#include "omc/ai/hunt_gather.hpp"

#include <algorithm>

#include "omc/ai/assess.hpp"
#include "omc/ai/hunt_sweep.hpp"
#include "omc/sim/nav.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

namespace {

constexpr int kSecond = sim::World::kTicksPerSecond;
constexpr std::int64_t kClearlyLarger = 400, kPlenty = 900, kLateAttack = 200, kEven = 100;
constexpr int kShortestWait = 15 * kSecond, kLongestWait = 60 * kSecond, kPutOff = 60 * kSecond, kForget = 90 * kSecond;

std::int64_t d2(Fixed ax, Fixed ay, Fixed bx, Fixed by) {
    const std::int64_t dx = std::int64_t(ax.raw()) - bx.raw(), dy = std::int64_t(ay.raw()) - by.raw();
    return dx * dx + dy * dy;
}

bool within(Fixed ax, Fixed ay, Fixed bx, Fixed by, Fixed r) { return d2(ax, ay, bx, by) <= std::int64_t(r.raw()) * r.raw(); }

std::int32_t region_of(const sim::World& w, const std::vector<std::int32_t>& regions, Fixed x, Fixed y) {
    const sim::NavGrid& g = w.nav();
    int cx = 0, cy = 0;
    if (!g.configured()) return -1;
    g.to_cell(x, y, cx, cy);
    if (!g.in_bounds(cx, cy)) return -1;
    const std::size_t i = std::size_t(cy) * std::size_t(g.width()) + std::size_t(cx);
    return i < regions.size() ? regions[i] : -1;
}

bool walks(const Unit& u) { return !u.flying && !u.walks_cliffs && !u.can_jump; }

template <class Near>
std::vector<std::vector<std::size_t>> clusters(std::size_t count, Near near) {
    std::vector<std::vector<std::size_t>> out;
    std::vector<std::size_t> rest(count);
    for (std::size_t i = 0; i < count; ++i) rest[i] = i;
    while (!rest.empty()) {
        std::vector<std::size_t> c{rest.front()};
        rest.erase(rest.begin());
        for (std::size_t k = 0; k < c.size(); ++k) {
            const std::size_t from = c[k];
            std::size_t kept = 0;
            for (std::size_t i : rest) {
                if (near(from, i)) c.push_back(i);
                else rest[kept++] = i;
            }
            rest.resize(kept);
        }
        std::sort(c.begin(), c.end());
        out.push_back(std::move(c));
    }
    return out;
}

}

const HuntGather::Defender* HuntGather::defender(std::uint32_t id) const {
    const auto it = std::lower_bound(known_.begin(), known_.end(), id, [](const Defender& d, std::uint32_t v) { return d.id < v; });
    return it != known_.end() && it->id == id ? &*it : nullptr;
}

bool HuntGather::held(std::uint32_t id) const { return std::binary_search(held_.begin(), held_.end(), id); }

bool HuntGather::safe(const Place& p, Fixed x, Fixed y, Fixed margin) const {
    for (std::uint32_t id : p.members) {
        const Defender* d = defender(id);
        if (d && within(x, y, d->x, d->y, d->reach + margin)) return false;
    }
    return true;
}

bool HuntGather::barred(Fixed x, Fixed y) const {
    for (const Place& p : places_)
        if (p.stage != Stage::Open && p.stage != Stage::Attack && !safe(p, x, y, Fixed::from_int(2))) return true;
    return false;
}

void HuntGather::observe(const sim::World& w, int32_t player) {
    std::vector<Defender> next;
    std::size_t old = 0;
    auto keep_unseen = [&](const Defender& d) {
        if (w.point_visible_to(player, d.x, d.y)) return;
        if (d.body.speed.raw() > 0 && w.tick() - d.seen > kForget) return;
        next.push_back(d);
    };
    for (const Unit& e : w.units()) {
        if (!e.alive || e.player < 0 || e.is_worker || e.constructing || !armed(e) || w.are_allied(e.player, player) ||
            w.player(e.player).defeated || !w.visible_to(player, e) || hidden_from(w, player, e))
            continue;
        Defender d;
        d.body = fighter_of(w, e);
        if (!d.body.armed()) continue;
        while (old < known_.size() && known_[old].id < e.id) keep_unseen(known_[old++]);
        if (old < known_.size() && known_[old].id == e.id) ++old;
        d.id = e.id;
        d.x = e.x;
        d.y = e.y;
        d.seen = w.tick();
        d.reach = d.body.range();
        if (e.speed.raw() > 0) d.reach = std::max(d.reach, e.acquire_range);
        d.reach = d.reach + e.radius + Fixed::from_int(1);
        next.push_back(d);
    }
    while (old < known_.size()) keep_unseen(known_[old++]);
    known_ = std::move(next);
    rebuild();
}

void HuntGather::rebuild() {
    std::vector<Place> before = std::move(places_);
    places_.clear();
    std::vector<bool> used(before.size(), false);
    const auto parts = clusters(known_.size(), [&](std::size_t a, std::size_t b) {
        return within(known_[a].x, known_[a].y, known_[b].x, known_[b].y, Fixed::from_int(10));
    });
    for (const auto& part : parts) {
        Place p;
        for (std::size_t i : part) {
            p.members.push_back(known_[i].id);
            p.foes.push_back(known_[i].body);
        }
        std::vector<std::uint32_t> troops;
        for (std::size_t k = 0; k < before.size(); ++k) {
            if (used[k]) continue;
            const Place& o = before[k];
            const bool shares = std::any_of(o.members.begin(), o.members.end(), [&](std::uint32_t id) {
                return std::binary_search(p.members.begin(), p.members.end(), id);
            });
            if (!shares) continue;
            used[k] = true;
            if (p.stage == Stage::Open || (p.troops.empty() && !o.troops.empty())) {
                p.stage = o.stage;
                p.placed = o.placed;
                p.x = o.x;
                p.y = o.y;
                p.until = o.until;
            }
            p.last_try = p.last_try || o.last_try;
            p.troops.insert(p.troops.end(), o.troops.begin(), o.troops.end());
        }
        std::sort(p.troops.begin(), p.troops.end());
        if (p.placed && !safe(p, p.x, p.y, Fixed::from_int(1))) p.placed = false;
        places_.push_back(std::move(p));
    }
}

struct HuntGather::Turn {
    HuntGather& me;
    sim::World& w;
    const std::vector<std::uint32_t>& army;
    const std::vector<std::int32_t>& regions;
    std::vector<Group> groups;

    const Unit& unit(std::uint32_t id) const { return w.units()[id]; }

    std::int64_t odds(const std::vector<std::uint32_t>& ids, const Place& p) const {
        std::vector<Fighter> us;
        us.reserve(ids.size());
        for (std::uint32_t id : ids) us.push_back(fighter_of(w, unit(id)));
        return odds_percent(us, p.foes);
    }

    std::int64_t distance(const Unit& u, const Place& p) const {
        std::int64_t best = -1;
        for (std::uint32_t id : p.members) {
            const Defender* d = me.defender(id);
            const std::int64_t v = d2(u.x, u.y, d->x, d->y);
            if (best < 0 || v < best) best = v;
        }
        return best;
    }

    bool useful(const Unit& u, const Place& p, const std::vector<std::int32_t>& around) const {
        const bool air = std::any_of(p.foes.begin(), p.foes.end(), [](const Fighter& f) { return f.flying; });
        const bool ground = std::any_of(p.foes.begin(), p.foes.end(), [](const Fighter& f) { return !f.flying; });
        if (armed(u) && !(air && can_hit(u, true)) && !(ground && can_hit(u, false))) return false;
        if (!walks(u)) return true;
        const std::int32_t r = region_of(w, regions, u.x, u.y);
        return r < 0 || around.empty() || std::binary_search(around.begin(), around.end(), r);
    }

    std::vector<std::int32_t> regions_around(const Place& p) const {
        std::vector<std::int32_t> out;
        for (std::uint32_t id : p.members) {
            const Defender* d = me.defender(id);
            const std::int32_t r = region_of(w, regions, d->x, d->y);
            if (r < 0) return {};
            out.push_back(r);
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    std::vector<Group> free_groups(const Place& p) const {
        std::vector<Group> out;
        const std::vector<std::int32_t> around = regions_around(p);
        for (const Group& g : groups) {
            Group f;
            f.distance = -1;
            bool fights = false;
            for (std::uint32_t id : g.units) {
                if (taken(id) || !useful(unit(id), p, around)) continue;
                f.units.push_back(id);
                fights = fights || armed(unit(id));
                const std::int64_t v = distance(unit(id), p);
                if (f.distance < 0 || v < f.distance) f.distance = v;
            }
            if (fights) out.push_back(std::move(f));
        }
        std::stable_sort(out.begin(), out.end(), [](const Group& a, const Group& b) { return a.distance < b.distance; });
        return out;
    }

    bool taken(std::uint32_t id) const {
        for (const Place& p : me.places_)
            if (std::binary_search(p.troops.begin(), p.troops.end(), id)) return true;
        return false;
    }

    bool others_busy(const Place& p) const {
        for (const Place& o : me.places_)
            if (&o != &p && !o.troops.empty()) return true;
        return false;
    }

    bool recruit(Place& p, std::vector<Group>& free) {
        const std::int64_t near = std::int64_t(Fixed::from_int(64).raw()) * Fixed::from_int(64).raw();
        std::size_t used = 0;
        std::int64_t now = p.troops.empty() ? 0 : odds(p.troops, p);
        while (used < free.size() && (now < kClearlyLarger || (now < kPlenty && free[used].distance <= near))) {
            const Group& g = free[used++];
            p.troops.insert(p.troops.end(), g.units.begin(), g.units.end());
            now = odds(p.troops, p);
        }
        free.erase(free.begin(), free.begin() + std::ptrdiff_t(used));
        std::sort(p.troops.begin(), p.troops.end());
        return now >= kClearlyLarger;
    }

    void send(std::uint32_t id, OrderType type, Fixed x, Fixed y) {
        const Unit& u = unit(id);
        if (type == OrderType::Move && !u.orders.empty() && u.orders.front().type == type &&
            within(u.orders.front().tx, u.orders.front().ty, x, y, Fixed::from_int(1)))
            return;
        issue_unless_same(w, id, Order{type, x, y, sim::kNoTarget});
    }

    bool exposed(const Place& p, std::uint32_t id) const { return !me.safe(p, unit(id).x, unit(id).y, unit(id).radius); }

    void choose_point(Place& p) const {
        std::uint32_t lead = p.troops.front();
        std::int64_t best = -1;
        bool best_safe = false;
        for (std::uint32_t id : p.troops) {
            const Unit& u = unit(id);
            const bool calm = me.safe(p, u.x, u.y, Fixed::from_int(2));
            const std::int64_t v = distance(u, p);
            if (best >= 0 && (best_safe && !calm)) continue;
            if (best >= 0 && best_safe == calm && v >= best) continue;
            best = v;
            best_safe = calm;
            lead = id;
        }
        const Unit& u = unit(lead);
        const Defender* goal = me.defender(p.members.front());
        for (std::uint32_t id : p.members) {
            const Defender* d = me.defender(id);
            if (d2(d->x, d->y, u.x, u.y) < d2(goal->x, goal->y, u.x, u.y)) goal = d;
        }
        p.placed = true;
        p.x = u.x;
        p.y = u.y;
        const sim::NavGrid& g = w.nav();
        std::vector<std::pair<Fixed, Fixed>> way;
        if (g.configured() && !u.flying) {
            int sx = 0, sy = 0, gx = 0, gy = 0;
            g.to_cell(u.x, u.y, sx, sy);
            g.to_cell(goal->x, goal->y, gx, gy);
            std::vector<sim::NavCell> path;
            if (g.in_bounds(sx, sy) && g.in_bounds(gx, gy)) sim::find_path(g, sx, sy, gx, gy, path, u.can_jump, false, u.walks_cliffs);
            for (const sim::NavCell& c : path) {
                Fixed x, y;
                g.cell_center(c.x, c.y, x, y);
                way.push_back({x, y});
            }
        } else {
            const Fixed dx = goal->x - u.x, dy = goal->y - u.y;
            const int steps = std::max(1, sim::isqrt(dx * dx + dy * dy).floor());
            for (int i = 0; i <= steps; ++i) way.push_back({u.x + dx * Fixed::from_ratio(i, steps), u.y + dy * Fixed::from_ratio(i, steps)});
        }
        for (const auto& [x, y] : way) {
            if (!me.safe(p, x, y, Fixed::from_int(2))) break;
            p.x = x;
            p.y = y;
        }
    }

    void start(Place& p) {
        p.stage = Stage::Gather;
        choose_point(p);
        std::int64_t wait = 0;
        for (std::uint32_t id : p.troops) {
            const Unit& u = unit(id);
            const Fixed dx = p.x - u.x, dy = p.y - u.y;
            wait = std::max(wait, std::int64_t(2 * kSecond) * sim::isqrt(dx * dx + dy * dy).raw() / std::max(1, u.speed.raw()));
        }
        p.until = w.tick() + int(std::clamp<std::int64_t>(wait, kShortestWait, kLongestWait));
    }

    void fall_back(const Place& p, const std::vector<Group>& near) {
        for (const Group& g : near) {
            const bool met = std::any_of(g.units.begin(), g.units.end(), [&](std::uint32_t id) { return exposed(p, id); });
            if (!met || odds(g.units, p) >= kClearlyLarger) continue;
            withdraw(p, g.units);
        }
    }

    void withdraw(const Place& p, const std::vector<std::uint32_t>& units) {
        std::uint32_t from = units.front();
        for (std::uint32_t id : units)
            if (distance(unit(id), p) < distance(unit(from), p)) from = id;
        const Unit& u = unit(from);
        const Defender* foe = me.defender(p.members.front());
        for (std::uint32_t id : p.members) {
            const Defender* d = me.defender(id);
            if (d2(d->x, d->y, u.x, u.y) < d2(foe->x, foe->y, u.x, u.y)) foe = d;
        }
        const Fixed ax = u.x - foe->x, ay = u.y - foe->y;
        const std::int32_t region = walks(u) ? region_of(w, regions, u.x, u.y) : -1;
        std::uint32_t refuge = sim::kNoTarget;
        std::int64_t best = -1;
        for (std::uint32_t id : army) {
            const Unit& o = unit(id);
            if (id == from || !me.safe(p, o.x, o.y, Fixed::from_int(2)) || std::binary_search(units.begin(), units.end(), id)) continue;
            if (region >= 0 && region_of(w, regions, o.x, o.y) != region) continue;
            const std::int64_t along = std::int64_t((o.x - u.x).raw()) * ax.raw() + std::int64_t((o.y - u.y).raw()) * ay.raw();
            const std::int64_t v = d2(o.x, o.y, u.x, u.y);
            if (along < 0 || (best >= 0 && v >= best)) continue;
            best = v;
            refuge = id;
        }
        Fixed x = u.x, y = u.y;
        if (refuge != sim::kNoTarget) {
            x = unit(refuge).x;
            y = unit(refuge).y;
        } else {
            const Fixed gap = sim::isqrt(ax * ax + ay * ay);
            if (gap.raw() > 0) {
                const Fixed far = foe->reach + Fixed::from_int(4);
                x = foe->x + ax / gap * far;
                y = foe->y + ay / gap * far;
            }
        }
        for (std::uint32_t id : units) {
            send(id, OrderType::Move, x, y);
            me.held_.push_back(id);
        }
    }

    void consider(Place& p) {
        if (p.stage == Stage::PutOff && w.tick() < p.until) return fall_back(p, free_groups(p));
        std::vector<Group> free = free_groups(p);
        const std::int64_t nearest = free.empty() ? 0 : odds(free.front().units, p);
        if (free.empty() || nearest >= kClearlyLarger || (p.members.size() == 1 && nearest >= kEven)) {
            p.stage = free.empty() && others_busy(p) ? Stage::Queued : Stage::Open;
            return;
        }
        if (!recruit(p, free) && others_busy(p)) {
            p.troops.clear();
            p.stage = Stage::Queued;
            return fall_back(p, free_groups(p));
        }
        start(p);
    }

    void gather(Place& p) {
        std::vector<Group> free;
        if (odds(p.troops, p) < kClearlyLarger) {
            free = free_groups(p);
            recruit(p, free);
        }
        if (!p.placed) choose_point(p);
        const Fixed near = Fixed::from_int(4) + Fixed::from_ratio(int(p.troops.size()), 8), ring = Fixed::from_int(4);
        std::vector<std::uint32_t> here, met, far;
        for (std::uint32_t id : p.troops) {
            const Unit& u = unit(id);
            const bool open = exposed(p, id);
            if (open) met.push_back(id);
            if (open || within(u.x, u.y, p.x, p.y, near) || !me.safe(p, u.x, u.y, ring)) here.push_back(id);
            else far.push_back(id);
        }
        const std::int64_t now = here.empty() ? 0 : odds(here, p);
        const bool all = here.size() == p.troops.size(), late = w.tick() >= p.until;
        const bool larger = now >= kPlenty || (now >= kClearlyLarger && all);
        if (larger || (late && (p.last_try || now >= kLateAttack)) || (!met.empty() && now >= kClearlyLarger)) {
            p.stage = Stage::Attack;
            return attack(p);
        }
        if (late || (all && !others_busy(p) && now < kClearlyLarger && !p.last_try)) {
            if (now >= kLateAttack) {
                p.stage = Stage::Attack;
                return attack(p);
            }
            p.stage = Stage::PutOff;
            p.until = w.tick() + kPutOff;
            p.last_try = true;
            p.troops.clear();
            return;
        }
        if (!met.empty()) withdraw(p, met);
        for (std::uint32_t id : far) send(id, OrderType::Move, p.x, p.y);
        for (std::uint32_t id : here)
            if (!std::binary_search(met.begin(), met.end(), id) && !unit(id).orders.empty() &&
                !within(unit(id).x, unit(id).y, p.x, p.y, near - Fixed::from_int(2)))
                w.stop(id);
    }

    void attack(Place& p) {
        if (!p.last_try && odds(p.troops, p) < kClearlyLarger) {
            const std::vector<std::uint32_t> before = p.troops;
            std::vector<Group> free = free_groups(p);
            if (recruit(p, free)) {
                start(p);
                return gather(p);
            }
            p.troops = before;
        }
        const Defender* goal = nullptr;
        std::int64_t best = -1;
        for (std::uint32_t id : p.troops) {
            const Unit& u = unit(id);
            for (std::uint32_t m : p.members) {
                const Defender* d = me.defender(m);
                const std::int64_t v = d2(u.x, u.y, d->x, d->y);
                if (best >= 0 && v >= best) continue;
                best = v;
                goal = d;
            }
        }
        if (goal)
            for (std::uint32_t id : p.troops) send(id, OrderType::AttackMove, goal->x, goal->y);
    }

    void run() {
        for (Place& p : me.places_) {
            std::vector<std::uint32_t> kept;
            for (std::uint32_t id : p.troops)
                if (std::binary_search(army.begin(), army.end(), id)) kept.push_back(id);
            p.troops = std::move(kept);
            if (p.troops.empty() && (p.stage == Stage::Gather || p.stage == Stage::Attack)) p.stage = Stage::Open;
        }
        for (Place& p : me.places_) {
            if (p.stage == Stage::Gather) gather(p);
            else if (p.stage == Stage::Attack) attack(p);
        }
        for (Place& p : me.places_)
            if (p.troops.empty()) {
                consider(p);
                if (p.stage == Stage::Gather) gather(p);
            }
    }
};

std::vector<std::uint32_t> HuntGather::command(sim::World& w, const std::vector<std::uint32_t>& army, const std::vector<std::int32_t>& regions) {
    if (w.tick() - last_tick_ > 2 * kSecond)
        for (Place& p : places_) {
            p.troops.clear();
            p.stage = Stage::Open;
            p.last_try = false;
        }
    last_tick_ = w.tick();
    held_.clear();
    if (places_.empty()) return army;
    Turn turn{*this, w, army, regions, {}};
    const auto parts = clusters(army.size(), [&](std::size_t a, std::size_t b) {
        const Unit &u = w.units()[army[a]], &v = w.units()[army[b]];
        return within(u.x, u.y, v.x, v.y, Fixed::from_int(5));
    });
    for (const auto& part : parts) {
        Group g;
        for (std::size_t i : part) g.units.push_back(army[i]);
        turn.groups.push_back(std::move(g));
    }
    turn.run();
    for (const Place& p : places_) held_.insert(held_.end(), p.troops.begin(), p.troops.end());
    std::sort(held_.begin(), held_.end());
    held_.erase(std::unique(held_.begin(), held_.end()), held_.end());
    std::vector<std::uint32_t> free;
    for (std::uint32_t id : army)
        if (!held(id)) free.push_back(id);
    return free;
}

}

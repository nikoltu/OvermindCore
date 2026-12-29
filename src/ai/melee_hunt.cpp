#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/ai/assess.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

static bool hunt_gather_old() {
    static const bool kOld = std::getenv("OMC_AI_HUNT_GATHER_OLD") != nullptr || std::getenv("OMC_AI_HUNT_SWEEP_OLD") != nullptr ||
                             std::getenv("OMC_AI_HUNT_LOCAL_OLD") != nullptr;
    return kOld;
}

bool MeleeAI::spot_seen(const sim::World& w, Fixed x, Fixed y) const {
    for (const Unit& u : w.units()) {
        if (!u.alive || aboard(u) || u.player != player_ || u.sight.raw() <= 0) continue;
        const Fixed r = u.sight > Fixed::from_int(2) ? u.sight - Fixed::from_int(1) : u.sight;
        const Fixed dx = u.x - x, dy = u.y - y;
        if (dx * dx + dy * dy <= r * r) return true;
    }
    return false;
}

void MeleeAI::run_hunt_scan(sim::World& w) {
    const std::size_t U = w.units().size();
    for (const Unit& e : w.units()) {
        if (!e.alive || e.player < 0 || e.player == player_ || w.are_allied(e.player, player_) || w.player(e.player).defeated) continue;
        if (w.defeat_rule_authored() ? !e.prevent_defeat : e.speed.raw() != 0) continue;
        if (!w.visible_to(player_, e)) continue;
        bool known = false;
        for (Seen& s : seen_)
            if (s.id == e.id) { s.x = e.x; s.y = e.y; s.flying = e.flying; known = true; break; }
        if (!known) seen_.push_back(Seen{e.id, e.x, e.y, e.flying});
    }
    for (std::size_t i = 0; i < seen_.size();) {
        const Seen& s = seen_[i];
        const Unit* e = s.id < U ? &w.units()[s.id] : nullptr;
        const bool there = e && e->alive && e->player >= 0 && e->player != player_ && !w.player(e->player).defeated &&
                           e->x == s.x && e->y == s.y;
        if (!there && spot_seen(w, s.x, s.y)) seen_.erase(seen_.begin() + long(i));
        else ++i;
    }
    if (!hunt_gather_old()) gather_.observe(w, player_);
    if (hunting_)
        for (HuntSweep& s : sweeps_)
            if (s.configured()) s.observe(w, player_);
    if (hunting_)
        for (HuntPoint& p : hunt_points_) {
            if (!p.done && spot_seen(w, p.x, p.y)) {
                p.done = true;
                p.done_tick = w.tick();
            } else if (p.done && p.site && w.tick() - p.done_tick > 90 * sim::World::kTicksPerSecond) {
                p.done = false;
                p.since = -1;
            }
        }
}

bool sort_tiebreak_old() {
    static const bool kOld = std::getenv("OMC_SORT_TIEBREAK_OLD") != nullptr;
    return kOld;
}

void order_hunt_sites(std::vector<std::pair<Fixed, Fixed>>& sites, Fixed ex, Fixed ey) {
    const bool tiebreak = !sort_tiebreak_old();
    std::sort(sites.begin(), sites.end(), [&](const auto& a, const auto& b) {
        const std::int64_t ax = (a.first - ex).raw(), ay = (a.second - ey).raw();
        const std::int64_t bx = (b.first - ex).raw(), by = (b.second - ey).raw();
        const std::int64_t da = ax * ax + ay * ay, db = bx * bx + by * by;
        if (da != db || !tiebreak) return da < db;
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
}

static bool hunt_sweep_old() {
    static const bool kOld = std::getenv("OMC_AI_HUNT_SWEEP_OLD") != nullptr;
    return kOld;
}

int32_t MeleeAI::region_at(const sim::World& w, Fixed x, Fixed y) {
    const sim::NavGrid& g = w.nav();
    if (!g.configured()) return -1;
    if (regions_w_ != g.width() || regions_h_ != g.height() || regions_.empty() ||
        (!hunt_sweep_old() && regions_revision_ != g.revision())) {
        regions_revision_ = g.revision();
        regions_ = sim::ground_regions(g, w.nav_claims());
        regions_w_ = g.width();
        regions_h_ = g.height();
    }
    int cx = 0, cy = 0;
    g.to_cell(x, y, cx, cy);
    if (!g.in_bounds(cx, cy)) return -1;
    return regions_[std::size_t(cy) * std::size_t(regions_w_) + std::size_t(cx)];
}

void MeleeAI::run_hunt(sim::World& w, const std::vector<uint32_t>& all) {
    if (all.empty()) return;
    if (hunt_points_.empty()) {
        hunt_points_.push_back(HuntPoint{cfg_.enemy_x, cfg_.enemy_y, false, -1, true, 0});
        std::vector<std::pair<Fixed, Fixed>> sites = cfg_.expansion_sites;
        order_hunt_sites(sites, cfg_.enemy_x, cfg_.enemy_y);
        for (const auto& s : sites) hunt_points_.push_back(HuntPoint{s.first, s.second, false, -1, true, 0});
        if (hunt_gas_)
            for (const Unit& g : w.units()) {
                if (!g.alive || !g.is_gas || (g.player >= 0 && (g.player == player_ || w.are_allied(g.player, player_)))) continue;
                bool dup = false;
                for (const HuntPoint& p : hunt_points_) {
                    const Fixed dx = p.x - g.x, dy = p.y - g.y;
                    if (dx * dx + dy * dy <= Fixed::from_int(1)) { dup = true; break; }
                }
                if (!dup) hunt_points_.push_back(HuntPoint{g.x, g.y, false, -1, true, 0});
            }
        if (has_bounds_) {
            const int x0 = bounds_.min_x.floor() + 8, x1 = bounds_.max_x.floor() - 8;
            const int y0 = bounds_.min_y.floor() + 8, y1 = bounds_.max_y.floor() - 8;
            for (int y = y0; y <= y1; y += 16)
                for (int x = x0; x <= x1; x += 16) {
                    const Fixed fx = Fixed::from_int(x), fy = Fixed::from_int(y);
                    if (w.nav().configured() && w.nav().is_blocked(fx, fy)) continue;
                    hunt_points_.push_back(HuntPoint{fx, fy});
                }
        }
    }
    std::vector<uint32_t> army = all;
    if (!hunt_gather_old()) {
        region_at(w, Fixed(), Fixed());
        gather_.observe(w, player_);
        army = gather_.command(w, all, regions_);
        if (seen_.empty()) return run_hunt_points(w, all);
        if (army.empty()) return;
    }
    auto reissue = [&](uint32_t id, const Order& o) { issue_unless_same(w, id, o); };
    static const bool kHuntLocalOld = std::getenv("OMC_AI_HUNT_LOCAL_OLD") != nullptr;
    static const bool kHuntReachOld = std::getenv("OMC_AI_HUNT_REACH_OLD") != nullptr;
    if (!seen_.empty() && !kHuntLocalOld) {
        std::vector<uint32_t> stranded;
        std::vector<int32_t> seen_region;
        if (!kHuntReachOld) {
            seen_region.reserve(seen_.size());
            for (const Seen& s : seen_) seen_region.push_back(region_at(w, s.x, s.y));
        }
        std::vector<bool> barred;
        for (const Seen& s : seen_) barred.push_back(gather_.barred(s.x, s.y));
        for (uint32_t id : army) {
            const Unit& u = w.unit(id);
            const int32_t ur = (kHuntReachOld || u.flying || u.walks_cliffs || u.can_jump) ? -1 : region_at(w, u.x, u.y);
            static const bool kHuntPlaneOld = std::getenv("OMC_AI_HUNT_PLANE_OLD") != nullptr;
            const bool any_plane = kHuntPlaneOld || !armed(u);
            auto reachable = [&](std::size_t i) {
                if (barred[i]) return false;
                if (!any_plane && !can_hit(u, seen_[i].flying)) return false;
                return ur < 0 || seen_region[i] < 0 || seen_region[i] == ur;
            };
            std::size_t best = seen_.size();
            std::int64_t bd = -1;
            for (std::size_t i = 0; i < seen_.size(); ++i) {
                if (!reachable(i)) continue;
                const std::int64_t dx = (seen_[i].x - u.x).raw(), dy = (seen_[i].y - u.y).raw();
                const std::int64_t d2 = dx * dx + dy * dy;
                if (bd < 0 || d2 < bd) { bd = d2; best = i; }
            }
            if (best == seen_.size()) {
                stranded.push_back(id);
                continue;
            }
            if (!u.orders.empty()) {
                const Order& f = u.orders.front();
                for (std::size_t i = 0; i < seen_.size(); ++i) {
                    if (!reachable(i)) continue;
                    bool cur = false;
                    if (f.type == OrderType::Attack) cur = f.target == seen_[i].id;
                    else if (f.type == OrderType::AttackMove) {
                        const Fixed hx = f.tx - seen_[i].x, hy = f.ty - seen_[i].y;
                        cur = hx * hx + hy * hy <= Fixed::from_int(1);
                    }
                    if (!cur) continue;
                    if (i != best) {
                        const Fixed cdx = seen_[i].x - u.x, cdy = seen_[i].y - u.y;
                        const Fixed bdx = seen_[best].x - u.x, bdy = seen_[best].y - u.y;
                        const Fixed cd = sim::isqrt(cdx * cdx + cdy * cdy), bdist = sim::isqrt(bdx * bdx + bdy * bdy);
                        if (cd < bdist + Fixed::from_int(2) || cd * Fixed::from_int(10) < bdist * Fixed::from_int(11)) best = i;
                    }
                    break;
                }
            }
            const Seen& t = seen_[best];
            bool gas = t.id < w.units().size() && w.unit(t.id).alive && w.unit(t.id).resource_left > 0 && w.visible_to(player_, w.unit(t.id));
            const Fixed gx = t.x - u.x, gy = t.y - u.y;
            gas = gas && gx * gx + gy * gy <= Fixed::from_int(12 * 12);
            if (gas)
                for (const Unit& e : w.units()) {
                    if (!e.alive || e.player < 0 || e.player == player_ || w.are_allied(e.player, player_) || e.speed.raw() == 0) continue;
                    if (e.wpn_damage.raw() <= 0 && e.wpn2_damage.raw() <= 0) continue;
                    const Fixed ex = e.x - u.x, ey = e.y - u.y;
                    if (ex * ex + ey * ey > Fixed::from_int(12 * 12) || !w.visible_to(player_, e)) continue;
                    gas = false;
                    break;
                }
            if (gas)
                reissue(id, Order{OrderType::Attack, Fixed(), Fixed(), t.id});
            else
                reissue(id, Order{OrderType::AttackMove, t.x, t.y, sim::kNoTarget});
        }
        if (!stranded.empty()) run_hunt_points(w, stranded);
        return;
    }
    if (!seen_.empty()) {
        Fixed cx, cy;
        for (uint32_t id : army) { cx = cx + w.unit(id).x; cy = cy + w.unit(id).y; }
        cx = cx / Fixed::from_int(int(army.size()));
        cy = cy / Fixed::from_int(int(army.size()));
        std::size_t best = 0;
        std::int64_t bd = -1;
        for (std::size_t i = 0; i < seen_.size(); ++i) {
            const std::int64_t dx = (seen_[i].x - cx).raw(), dy = (seen_[i].y - cy).raw();
            const std::int64_t d2 = dx * dx + dy * dy;
            if (bd < 0 || d2 < bd) { bd = d2; best = i; }
        }
        const Seen& t = seen_[best];
        const bool live = t.id < w.units().size() && w.unit(t.id).alive && w.visible_to(player_, w.unit(t.id));
        for (uint32_t id : army) {
            const Unit& u = w.unit(id);
            const Fixed dx = t.x - u.x, dy = t.y - u.y;
            if (live && dx * dx + dy * dy <= Fixed::from_int(12 * 12))
                reissue(id, Order{OrderType::Attack, Fixed(), Fixed(), t.id});
            else
                reissue(id, Order{OrderType::AttackMove, t.x, t.y, sim::kNoTarget});
        }
        return;
    }
    run_hunt_points(w, army);
}

void MeleeAI::run_hunt_points(sim::World& w, const std::vector<uint32_t>& army) {
    if (!hunt_sweep_old()) return run_hunt_sweep(w, army);
    auto reissue = [&](uint32_t id, const Order& o) { issue_unless_same(w, id, o); };
    bool any_open = false;
    for (const HuntPoint& p : hunt_points_)
        if (!p.done) any_open = true;
    if (!any_open)
        for (HuntPoint& p : hunt_points_) {
            p.done = false;
            p.since = -1;
        }
    const std::size_t squads = std::min<std::size_t>(4, std::max<std::size_t>(1, army.size() / 3));
    std::vector<std::size_t> taken;
    for (std::size_t k = 0; k < squads; ++k) {
        Fixed cx, cy;
        int n = 0;
        for (std::size_t i = k; i < army.size(); i += squads) {
            cx = cx + w.unit(army[i]).x;
            cy = cy + w.unit(army[i]).y;
            ++n;
        }
        if (n == 0) continue;
        cx = cx / Fixed::from_int(n);
        cy = cy / Fixed::from_int(n);
        std::size_t best = hunt_points_.size();
        std::int64_t bd = -1;
        for (int pass = 0; pass < 2 && best == hunt_points_.size(); ++pass)
            for (std::size_t i = 0; i < hunt_points_.size(); ++i) {
                if (hunt_points_[i].done) continue;
                if (pass == 0 && std::find(taken.begin(), taken.end(), i) != taken.end()) continue;
                const std::int64_t dx = (hunt_points_[i].x - cx).raw() >> 4, dy = (hunt_points_[i].y - cy).raw() >> 4;
                const std::int64_t d2 = (dx * dx + dy * dy) * (hunt_points_[i].site ? 1 : 4);
                if (bd < 0 || d2 < bd) { bd = d2; best = i; }
            }
        if (best == hunt_points_.size()) continue;
        taken.push_back(best);
        HuntPoint& p = hunt_points_[best];
        if (p.since < 0) p.since = w.tick();
        else if (w.tick() - p.since > 60 * sim::World::kTicksPerSecond) {
            p.done = true;
            p.done_tick = w.tick();
        }
        for (std::size_t i = k; i < army.size(); i += squads)
            reissue(army[i], Order{OrderType::AttackMove, p.x, p.y, sim::kNoTarget});
    }
}

void MeleeAI::run_hunt_sweep(sim::World& w, const std::vector<uint32_t>& army) {
    if (!sweeps_[0].configured()) {
        std::vector<std::pair<Fixed, Fixed>> sites;
        for (const HuntPoint& p : hunt_points_)
            if (p.site) sites.push_back({p.x, p.y});
        for (HuntSweep& s : sweeps_) {
            s.configure(sites, has_bounds_ ? &bounds_ : nullptr);
            s.observe(w, player_);
        }
    }
    region_at(w, Fixed(), Fixed());
    std::vector<uint32_t> ground, air;
    for (uint32_t id : army) (w.unit(id).flying ? air : ground).push_back(id);
    const HuntGather* gather = hunt_gather_old() ? nullptr : &gather_;
    sweeps_[0].command(w, ground, regions_, gather);
    sweeps_[1].command(w, air, regions_, gather);
}

}

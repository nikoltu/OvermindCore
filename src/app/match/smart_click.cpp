#include "match_internal.hpp"
#include <algorithm>

namespace omc::app {

namespace {

bool within_one(const Unit& u, sim::Fixed x, sim::Fixed y) {
    const sim::Fixed r = u.radius + sim::Fixed::from_int(1);
    const sim::Fixed dx = u.x - x, dy = u.y - y;
    return dx * dx + dy * dy <= r * r;
}

bool serves(const sim::World& world, const Unit& u, int player) {
    if (u.resource_left > 0 || u.is_gas) return true;
    return (u.player == player && (world.is_halted(u.id) || world.wants_builder(u.id))) || (u.cargo_space > 0 && world.are_allied(u.player, player));
}

}

bool near_foot_counts(const PickVolumes& shaped, std::uint32_t id, std::uint32_t body) {
    std::vector<PickVolume> shapes;
    return id == body || Control::order_pick_old() || !shaped.volumes(id, shapes);
}

void MeleeGame::find_smart_node(SmartTarget& t) const {
    sim::Fixed best_d2;
    for (const Unit& u : world_.units()) {
        const bool neutral_resource = u.alive && u.player < 0;
        const bool own_gas = u.alive && u.is_gas && u.player == cfg_.human_player;
        if (!neutral_resource && !own_gas) continue;
        if (u.resource_raw && world_.gas_harvest_ordered()) {
            if (t.raw_node == sim::kNoTarget && !geyser_covered(u)) {
                const sim::Fixed rr = u.radius + sim::Fixed::from_ratio(1, 2);
                const sim::Fixed ex = u.x - t.gx, ey = u.y - t.gy;
                if (ex * ex + ey * ey <= rr * rr && near_foot_counts(pick_volumes_, u.id, t.body)) t.raw_node = u.id;
            }
            continue;
        }
        sim::Fixed r = u.radius + sim::Fixed::from_int(2);
        sim::Fixed dx = u.x - t.gx, dy = u.y - t.gy, d2 = dx * dx + dy * dy;
        if (d2 > r * r || !near_foot_counts(pick_volumes_, u.id, t.body)) continue;
        if (t.node == sim::kNoTarget || d2 < best_d2) { t.node = u.id; best_d2 = d2; }
    }
}

std::uint32_t MeleeGame::smart_halted_site(const SmartTarget& t) const {
    const bool worker = std::any_of(selection_.begin(), selection_.end(), [this](std::uint32_t id) {
        return id < world_.units().size() && world_.unit(id).alive && world_.unit(id).is_worker;
    });
    for (const Unit& u : world_.units()) {
        if (!u.alive || u.player != cfg_.human_player || !(world_.is_halted(u.id) || (worker && world_.wants_builder(u.id)))) continue;
        if (within_one(u, t.gx, t.gy) && near_foot_counts(pick_volumes_, u.id, t.body)) return u.id;
    }
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::smart_transport(const SmartTarget& t) const {
    for (const Unit& u : world_.units()) {
        if (!u.alive || u.cargo_space <= 0) continue;
        if (!world_.are_allied(u.player, cfg_.human_player)) continue;
        if (within_one(u, t.gx, t.gy) && near_foot_counts(pick_volumes_, u.id, t.body)) return u.id;
    }
    return sim::kNoTarget;
}

bool MeleeGame::refuse_raw_node(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    std::vector<std::uint32_t> rest;
    bool refused = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        if (world_.unit(id).is_worker && world_.unit(id).player == cfg_.human_player) refused = true;
        else rest.push_back(id);
    }
    if (!refused) return false;
    world_.report_error(cfg_.human_player, sim::CmdError::MustBuildRefineryFirst);
    if (!rest.empty()) ctrl.issue_command(world_, rest, f.at(), false, in.shift);
    return true;
}

MeleeGame::SmartTarget MeleeGame::smart_target(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    SmartTarget t;
    t.have_point = ctrl.ground_point(world_, f.at(), t.gx, t.gy);
    static const bool kFeetOld = std::getenv("OMC_SMART_FEET_OLD") != nullptr;
    const std::uint32_t body = kFeetOld ? sim::kNoTarget : ctrl.body_under(world_, f.at());
    SmartTarget at = t;
    at.body = body;
    if (body != sim::kNoTarget && serves(world_, world_.unit(body), cfg_.human_player)) {
        at.have_point = true;
        at.gx = world_.unit(body).x;
        at.gy = world_.unit(body).y;
    }
    if (at.have_point) find_smart_node(at);
    t.node = at.node;
    t.raw_node = at.raw_node;
    t.enemy_under = ctrl.pick_target(world_, f.at()) != sim::kNoTarget;
    if (t.enemy_under) t.node = sim::kNoTarget;
    if (t.node != sim::kNoTarget || t.enemy_under) return t;
    if (t.raw_node != sim::kNoTarget) t.raw_refused = refuse_raw_node(f);
    t.resume = smart_halted_site(at);
    if (t.resume == sim::kNoTarget) t.transport = smart_transport(at);
    return t;
}

std::vector<std::uint32_t> MeleeGame::smart_rally(const SmartTarget& t, bool queued) {
    std::vector<std::uint32_t> producers;
    if (!t.have_point || !cat_) return producers;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player || u.constructing || u.catalog_id.empty())
            continue;
        const std::string props =
            u.flying ? cat_->liftoff_target(u.catalog_id) : u.catalog_id;
        if (props.empty() || cat_->unit_rally_ability(props).empty()) continue;
        rally_unit(id, t.gx, t.gy, queued);
        producers.push_back(id);
    }
    return producers;
}

void MeleeGame::smart_resume(std::uint32_t site) {
    int places = world_.builder_places(site);
    for (std::uint32_t id : selection_)
        if (id < world_.units().size() && world_.unit(id).alive &&
            world_.unit(id).is_worker && world_.unit(id).construct_target != site) {
            if (route_action()) {
                ClientAction ab;
                ab.kind = ActionKind::AssignBuilder;
                ab.units = {id};
                ab.target = site;
                act(std::move(ab));
            } else {
                world_.assign_builder(id, site);
            }
            if (--places <= 0) break;
        }
}

void MeleeGame::smart_load(const PointerFrame& f, std::uint32_t transport) {
    const render::InputState& in = f.in;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size() || id == transport) continue;
        const Unit& p = world_.unit(id);
        if (!p.alive || p.player != cfg_.human_player || p.cargo_size <= 0 || p.cargo_space > 0)
            continue;
        order_unit(id, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), transport},
                     in.shift);
    }
}

void MeleeGame::smart_gather(const PointerFrame& f, std::uint32_t node) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    std::vector<std::uint32_t> non_workers;
    ClientAction ga;
    ga.kind = ActionKind::GatherNode;
    ga.target = node;
    ga.flags = in.shift ? 1 : 0;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const bool is_scv = id < layout_.unit_type.size() && layout_.unit_type[id] == "SCV";
        if (!(is_scv || world_.unit(id).is_worker)) {
            if (ctx_.match.controls(cfg_.human_player, id)) non_workers.push_back(id);
            continue;
        }
        ga.units.push_back(id);
    }
    if (!ga.units.empty()) {
        if (route_action()) act(ga);
        else gather_node(ga);
    }
    if (!non_workers.empty())
        ctrl.issue_command(world_, non_workers, f.at(),
                            false,  in.shift);
}

void MeleeGame::smart_move(const PointerFrame& f, const std::vector<std::uint32_t>& producers) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    if (producers.empty()) {
        ctrl.issue_command(world_, selection_, f.at(), false, in.shift);
        return;
    }
    std::vector<std::uint32_t> movers;
    movers.reserve(selection_.size());
    for (std::uint32_t id : selection_)
        if (std::find(producers.begin(), producers.end(), id) == producers.end())
            movers.push_back(id);
    if (!movers.empty())
        ctrl.issue_command(world_, movers, f.at(),
                            false,  in.shift);
}

void MeleeGame::trace_smart(const PointerFrame& f, const SmartTarget& t, std::size_t producers) const {
    const render::InputState& in = f.in;
    std::fprintf(stderr,
        "[smart] tick %d at (%.0f, %.0f) ground %d (%.3f, %.3f) node %u resume %u transport %u producers %zu raw_refused %d\n",
                 world_.tick(), double(in.mouse_x), double(in.mouse_y), int(t.have_point), t.gx.to_double(),
                     t.gy.to_double(), unsigned(t.node),
                 unsigned(t.resume), unsigned(t.transport), producers, int(t.raw_refused));
    if (t.have_point) {
        std::fprintf(stderr, "[smart]   ground z along y at x %.1f:", t.gx.to_double());
        for (int k = -6; k <= 6; ++k)
            std::fprintf(stderr, " %.1f:%.2f", t.gy.to_double() + k, double(ground_z_at(float(t.gx.to_double()),
                float(t.gy.to_double()) + float(k))));
        std::fprintf(stderr, "\n");
    }
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const Unit& su = world_.units()[id];
        if (su.orders.empty()) std::fprintf(stderr, "[smart]   %u %s at (%.3f, %.3f): no order\n", unsigned(id),
            su.catalog_id.c_str(), su.x.to_double(), su.y.to_double());
        else std::fprintf(stderr, "[smart]   %u %s at (%.3f, %.3f): order %d to (%.3f, %.3f) target %u\n",
            unsigned(id), su.catalog_id.c_str(), su.x.to_double(),
                          su.y.to_double(), int(su.orders.front().type), su.orders.front().tx.to_double(),
                              su.orders.front().ty.to_double(), unsigned(su.orders.front().target));
    }
}

void MeleeGame::smart_click(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    const SmartTarget t = smart_target(f);
    const std::vector<std::uint32_t> producers = smart_rally(t, f.in.shift);
    if (!t.raw_refused) {
        if (t.resume != sim::kNoTarget) smart_resume(t.resume);
        else if (t.transport != sim::kNoTarget) smart_load(f, t.transport);
        else if (t.node != sim::kNoTarget &&
            size_t(cfg_.human_player) < layout_.players.size()) smart_gather(f, t.node);
        else smart_move(f, producers);
    }
    if (std::getenv("OMC_SMART_TRACE")) trace_smart(f, t, producers.size());
    if (!t.raw_refused) {
        const std::uint32_t cue = t.enemy_under                 ? ctrl.pick_target(world_, f.at())
                                  : t.node != sim::kNoTarget   ? t.node
                                  : t.resume != sim::kNoTarget ? t.resume
                                                               : t.transport;
        cue_after_order(t.have_point, float(t.gx.to_double()), float(t.gy.to_double()), cue);
    }
    sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
}

}

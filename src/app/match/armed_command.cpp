#include "match_internal.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

namespace {

const formats::Model* ghost_model_of(const MatchContext& ctx, const std::string& unit_id) {
    std::string actor = data::unit_actor_id(*ctx.cat, unit_id);
    if (actor.empty()) actor = unit_id;
    std::string pm = ctx.cat->scalar("CActorUnit", actor, "PlacementModel").value_or("");
    for (std::size_t at; (at = pm.find("##unitName##")) != std::string::npos;)
        pm.replace(at, 12, ctx.cat->actor_unit_name(actor, "CActorUnit"));
    const formats::Model* m = pm.empty() ? nullptr : ctx.models->cmodel(*ctx.store, pm);
    if (!m) m = ctx.models->cmodel(*ctx.store, unit_id);
    return m;
}

std::uint32_t type_hash(const std::string& s) {
    std::uint32_t h = 2166136261u;
    for (char c : s) {
        h ^= std::uint8_t(c);
        h *= 16777619u;
    }
    return h;
}

}

static bool steps_aside(const MatchContext& ctx, const Unit& u) {
    static const bool old = std::getenv("OMC_SITE_STEP_ASIDE_OLD") != nullptr;
    return !old && u.speed.raw() != 0 && (u.flying || u.player == ctx.cfg.human_player);
}

void ArmedCommand::set_ghost(const MatchContext& ctx, const CameraRig& camera, const std::string& unit_id,
                             sim::Fixed x, sim::Fixed y, bool rules_ok, bool append) {
    if (!append) {
        ghost.active = !unit_id.empty();
        ghost.unit_id = unit_id;
        ghost.x = float(x.to_double());
        ghost.y = float(y.to_double());
        ghost.ok = rules_ok;
        ghost.cells.clear();
        ghost.cell_ok.clear();
    }
    if (!ctx.cat || unit_id.empty()) return;
    const bool gas = !append && unit_id == proto.catalog_id && proto.requires_vespene;
    const int ox = int(std::floor(x.to_double())), oy = int(std::floor(y.to_double()));
    for (const std::pair<int, int>& c : ctx.cat->unit_pathing_footprint_offsets(unit_id)) {
        const int cx = ox + c.first, cy = oy + c.second;
        bool ok = rules_ok && cx >= 0 && cy >= 0 && float(cx) < camera.map_w && float(cy) < camera.map_h;
        if (ok && ctx.world.placement().configured()) {
            int gx = 0, gy = 0;
            ctx.world.placement().to_cell(sim::Fixed::from_double(cx + 0.5), sim::Fixed::from_double(cy + 0.5), gx, gy);
            ok = ctx.world.placement().can_place(gx, gy, 1, 1,  gas);
        }
        if (ok)
            for (const Unit& u : ctx.world.units()) {
                if (!u.alive || u.flying || steps_aside(ctx, u) || (gas && u.is_gas && u.resource_left > 0)) continue;
                if (append && u.addon_body_kind != sim::World::kAddonNone && u.addon_host == sim::kNoTarget) continue;
                const double ux = u.x.to_double(), uy = u.y.to_double(), r = u.radius.to_double();
                const double nx = std::clamp(ux, double(cx), double(cx + 1)), ny = std::clamp(uy, double(cy),
                    double(cy + 1));
                if ((ux - nx) * (ux - nx) + (uy - ny) * (uy - ny) < r * r) {
                    ok = false;
                    break;
                }
            }
        ghost.cells.emplace_back(cx, cy);
        ghost.cell_ok.push_back(ok ? 1 : 0);
    }
}

const formats::Model* ArmedCommand::ghost_model(const MatchContext& ctx) const {
    if (!ghost.active || !ctx.cat || !ctx.models || !ctx.store) return nullptr;
    return ghost_model_of(ctx, ghost.unit_id);
}

const formats::Model* ArmedCommand::warp_model(const MatchContext& ctx) const {
    if (!warp_ghost.active || !warp || warp_ghost.unit_id.empty() || !ctx.cat || !ctx.models || !ctx.store)
        return nullptr;
    return ghost_model_of(ctx, warp_ghost.unit_id);
}

bool ArmedCommand::draws_warp_in(const MatchContext& ctx, const std::string& catalog_id, const formats::Model* drawn) {
    static const bool kOld = std::getenv("OMC_WARPIN_PRESENT_OLD") != nullptr;
    if (kOld || !drawn || !ctx.models || !ctx.store || catalog_id.empty()) return false;
    if (!ctx.models->build_ready(*ctx.store, catalog_id)) return false;
    auto it = warp_build_model.find(catalog_id);
    if (it == warp_build_model.end())
        it = warp_build_model.emplace(catalog_id, ctx.models->ensure_build(*ctx.store, catalog_id)).first;
    return it->second != nullptr && it->second == drawn;
}

bool ArmedCommand::any() const {
    return casting() || warp || build || refinery || land || unload || defender || root || moving();
}

void ArmedCommand::clear() {
    cancel_cast();
    clear_warp();
    build = refinery = false;
    clear_land();
    clear_unload();
    clear_defender();
    clear_root();
    clear_moves();
}

void ArmedCommand::clear_warp() {
    warp = false;
    warp_gate = sim::kNoTarget;
    warp_unit.clear();
}

void ArmedCommand::clear_land() {
    land = false;
    land_unit = sim::kNoTarget;
    land_addon.clear();
}

void ArmedCommand::clear_unload() {
    unload = false;
    unload_unit = sim::kNoTarget;
}

void ArmedCommand::clear_defender() {
    defender = false;
    liberator = sim::kNoTarget;
}

void ArmedCommand::clear_root() {
    root = false;
    root_abil.clear();
}

bool build_site_old() {
    static const bool old = std::getenv("OMC_BUILD_SITE_OLD") != nullptr;
    return old;
}

bool ArmedCommand::site_fits(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy, bool grid,
                             std::uint32_t builder, sim::CmdError& why) const {
    why = sim::CmdError::None;
    const bool inside = wx.to_double() >= 0.0 && wy.to_double() >= 0.0 && wx.to_double() <= double(camera.map_w) &&
                        wy.to_double() <= double(camera.map_h);
    if (inside && builder != sim::kNoTarget && !ctx.world.build_site_fits(builder, wx, wy, proto, why)) {
        if (why == sim::CmdError::None) why = sim::CmdError::CantBuildLocationBlocked;
        return false;
    }
    if (site_clear(ctx, camera, wx, wy, grid)) return true;
    why = sim::CmdError::CantBuildLocationBlocked;
    if (!inside) return false;
    if (!ctx.world.creep_placement_ok(proto, wx, wy))
        why = proto.requires_creep ? sim::CmdError::CantBuildTooFarFromCreepSource : sim::CmdError::CantBuildTooCloseToCreepSource;
    else if (!ctx.world.resource_halo_ok(proto, wx, wy)) why = sim::CmdError::CantBuildTooCloseToResources;
    else if (proto.requires_vespene && !on_live_gas(ctx, wx, wy)) why = sim::CmdError::CantBuildOnThat;
    else if (proto.needs_power && !ctx.world.powered_at(wx, wy, ctx.cfg.human_player))
        why = sim::CmdError::CantBuildTooFarFromBuildPowerSource;
    return false;
}

void ArmedCommand::show_site(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy, bool funds,
                             bool fits, sim::CmdError why) {
    const bool blocked = !fits && why == sim::CmdError::CantBuildLocationBlocked;
    set_ghost(ctx, camera, proto.catalog_id, wx, wy, funds && (fits || blocked), false);
    if (!funds) return;
    if (fits) {
        std::fill(ghost.cell_ok.begin(), ghost.cell_ok.end(), char(1));
        return;
    }
    ghost.ok = false;
    const sim::TerrainMap& ground = ctx.world.placement();
    if (blocked && ground.configured()) {
        const std::uint8_t level = ground.level_at(wx, wy);
        for (std::size_t i = 0; i < ghost.cells.size(); ++i)
            if (ground.level_at(sim::Fixed::from_double(ghost.cells[i].first + 0.5), sim::Fixed::from_double(ghost.cells[i].second + 0.5)) != level)
                ghost.cell_ok[i] = 0;
    }
    if (std::find(ghost.cell_ok.begin(), ghost.cell_ok.end(), char(0)) == ghost.cell_ok.end())
        std::fill(ghost.cell_ok.begin(), ghost.cell_ok.end(), char(0));
}

bool ArmedCommand::site_clear(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy,
                              bool grid) const {
    bool clear = wx.to_double() >= 0.0 && wy.to_double() >= 0.0 &&
                 wx.to_double() <= double(camera.map_w) && wy.to_double() <= double(camera.map_h);
    if (clear && grid && !on_grid(ctx, wx, wy)) clear = false;
    if (clear)
        for (const Unit& u : ctx.world.units()) {
            if (!u.alive || steps_aside(ctx, u)) continue;
            if (proto.requires_vespene && u.is_gas && u.resource_left > 0)
                continue;
            const sim::Fixed dx = u.x - wx, dy = u.y - wy;
            const sim::Fixed rr = proto.radius + u.radius;
            if (dx * dx + dy * dy < rr * rr) { clear = false; break; }
        }
    if (clear && !ctx.world.creep_placement_ok(proto, wx, wy)) clear = false;
    if (clear && !ctx.world.resource_halo_ok(proto, wx, wy)) clear = false;
    if (clear && proto.requires_vespene && !on_live_gas(ctx, wx, wy))
        clear = false;
    if (clear && proto.needs_power && !ctx.world.powered_at(wx, wy, ctx.cfg.human_player))
        clear = false;
    return clear;
}

void ArmedCommand::snap_site(const MatchContext& ctx, sim::Fixed& wx, sim::Fixed& wy) const {
    if (!ctx.cat || proto.catalog_id.empty()) return;
    double sfx = 0.5, sfy = 0.5;
    if (!ctx.cat->unit_placement_grid_phase(proto.catalog_id, sfx, sfy)) return;
    auto snap = [](sim::Fixed v,
        double phase) { return sim::Fixed::from_double(std::floor(v.to_double() - phase + 0.5) + phase); };
    wx = snap(wx, sfx);
    wy = snap(wy, sfy);
}

bool ArmedCommand::on_grid(const MatchContext& ctx, sim::Fixed wx, sim::Fixed wy) const {
    if (!ctx.world.placement().configured()) return true;
    int gcx = 0, gcy = 0;
    ctx.world.placement().to_cell(wx, wy, gcx, gcy);
    int gminx = 0, gmaxx = 0, gminy = 0, gmaxy = 0;
    for (const std::pair<std::int16_t, std::int16_t>& o : proto.footprint_offsets) {
        if (o.first < gminx) gminx = o.first;
        if (o.first > gmaxx) gmaxx = o.first;
        if (o.second < gminy) gminy = o.second;
        if (o.second > gmaxy) gmaxy = o.second;
    }
    return ctx.world.can_place_past_hidden(ctx.world.placement(), gcx + gminx, gcy + gminy, gmaxx - gminx + 1,
        gmaxy - gminy + 1,
                                        proto.requires_vespene) &&
           sim::footprint_clear_of_nobuild(ctx.world, ctx.world.placement(), gcx + gminx, gcy + gminy,
               gmaxx - gminx + 1,
                                           gmaxy - gminy + 1);
}

bool ArmedCommand::on_live_gas(const MatchContext& ctx, sim::Fixed wx, sim::Fixed wy) {
    for (const sim::Unit& n : ctx.world.units()) {
        if (!n.alive || !n.is_gas || n.resource_left <= 0) continue;
        const sim::Fixed dx = n.x - wx, dy = n.y - wy;
        const sim::Fixed rr = n.radius.raw() > 0 ? n.radius : sim::Fixed::from_int(1);
        if (dx * dx + dy * dy <= rr * rr) return true;
    }
    return false;
}

void ArmedCommand::rebuild_groups(const MatchContext& ctx, const std::vector<std::string>& unit_types) {
    std::vector<std::uint32_t> units;
    std::vector<std::uint32_t> types;
    std::vector<int> prio;
    units.reserve(ctx.selection.size());
    for (std::uint32_t id : ctx.selection) {
        if (id >= ctx.world.units().size() || !ctx.world.unit(id).alive) continue;
        const Unit& u = ctx.world.unit(id);
        const std::string& tok = id < unit_types.size() && !unit_types[id].empty()
                                     ? unit_types[id]
                                     : u.catalog_id;
        units.push_back(id);
        types.push_back(type_hash(ctx.cat && !tok.empty() ? ctx.cat->unit_subgroup_alias(tok) : tok));
        std::optional<int> authored;
        if (ctx.cat && !tok.empty()) authored = ctx.cat->unit_subgroup_priority(tok);
        int p;
        if (authored) {
            p = *authored;
        } else {
            p = 1;
            if (u.speed.raw() == 0) p = 8;
            else if (u.wpn_damage.raw() > 0) p = 5;
        }
        prio.push_back(p);
    }
    const std::size_t prev_active = groups.active;
    groups = SelectionGroups::build(units, types, prio);
    std::vector<std::uint32_t> members = units;
    std::sort(members.begin(), members.end());
    if (members == group_members && prev_active < groups.subgroups.size()) groups.active = prev_active;
    group_members = std::move(members);
}

std::vector<std::uint32_t> ArmedCommand::ordered_selection(const MatchContext& ctx) const {
    if (groups.subgroups.empty()) return ctx.selection;
    const std::size_t a =
        groups.active < groups.subgroups.size() ? groups.active : 0;
    std::vector<std::uint32_t> ordered = groups.subgroups[a].units;
    for (std::uint32_t id : ctx.selection) {
        bool in_active = false;
        for (std::uint32_t x : groups.subgroups[a].units)
            if (x == id) { in_active = true; break; }
        if (!in_active) ordered.push_back(id);
    }
    return ordered;
}

bool MeleeGame::consume_modal_target(sim::Fixed wx, sim::Fixed wy, bool queued) {
    if (!armed_.moving() || selection_.empty()) return false;
    static const bool kModalQueueOld = std::getenv("OMC_MODAL_QUEUE_OLD") != nullptr;
    if (kModalQueueOld) queued = false;
    std::vector<app::FormationTarget> slots;
    if (armed_.move || armed_.attack)
        slots = app::formation_targets(world_, selection_, wx, wy, armed_.formation_diameter[0],
            armed_.formation_diameter[1]);
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        sim::Order o;
        sim::Fixed ux = wx, uy = wy;
        for (const app::FormationTarget& t : slots)
            if (t.id == id) { ux = t.x; uy = t.y; break; }
        if (armed_.move) {
            o.type = sim::OrderType::Move;
            o.tx = ux;
            o.ty = uy;
            o.lone = slots.size() == 1;
        } else if (armed_.attack) {
            o.type = sim::OrderType::AttackMove;
            o.tx = ux;
            o.ty = uy;
        } else {
            const Unit& u = world_.unit(id);
            o.type = sim::OrderType::Patrol;
            o.tx = wx;
            o.ty = wy;
            o.px = u.x;
            o.py = u.y;
            o.lone = selection_.size() == 1;
            if (queued)
                for (auto it = u.orders.rbegin(); it != u.orders.rend(); ++it)
                    if (it->tx.raw() != 0 || it->ty.raw() != 0) {
                        o.px = it->tx;
                        o.py = it->ty;
                        break;
                    }
        }
        order_unit(id, o, queued);
    }
    cue_confirm_point(float(wx.to_double()), float(wy.to_double()), armed_.attack);
    sound_.play_order(ctx_, camera_, human_lead_caster(), armed_.attack
        ? data::UnitEvent::AttackOrder : data::UnitEvent::Confirm,
                   kUiCueTrim);
    if (queued) {
        armed_.modal_shift_kept = true;
        return true;
    }
    armed_.clear_moves();
    armed_.modal_shift_kept = false;
    return true;
}

std::uint32_t MeleeGame::builder_for(sim::Fixed wx, sim::Fixed wy) const {
    static const bool kFirstOld = std::getenv("OMC_BUILDER_FIRST_OLD") != nullptr;
    std::uint32_t best = sim::kNoTarget;
    bool best_busy = true;
    sim::Fixed best_d = sim::Fixed::from_int(0);
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const Unit& u = world_.unit(id);
        if (!u.alive || !u.is_worker || u.player != cfg_.human_player) continue;
        if (kFirstOld) return id;
        const bool busy = u.construct_target != sim::kNoTarget || world_.worker_committed(id) ||
                          std::any_of(order_rules_.build_queue.begin(), order_rules_.build_queue.end(),
                                      [&](const auto& b) { return b.worker == id; });
        const sim::Fixed dx = u.x - wx, dy = u.y - wy;
        const sim::Fixed d = dx * dx + dy * dy;
        if (best != sim::kNoTarget && (busy != best_busy ? busy : !(d < best_d))) continue;
        best = id;
        best_busy = busy;
        best_d = d;
    }
    return best;
}

void MeleeGame::place_pending_build(sim::Fixed wx, sim::Fixed wy, bool have, bool shift) {
    bool placed = false;
    std::uint32_t bw = sim::kNoTarget;
    if (armed_.build_caster != sim::kNoTarget) {
        if (armed_.build_caster < world_.units().size() &&
            world_.unit(armed_.build_caster).alive) bw = armed_.build_caster;
    } else {
        bw = builder_for(wx, wy);
    }
    if (bw != sim::kNoTarget && have) {
        static const bool kBuildClickGridOld = std::getenv("OMC_BUILD_CLICK_GRID_OLD") != nullptr;
        if (!kBuildClickGridOld) snap_build_site(wx, wy);
        sim::CmdError why = sim::CmdError::None;
        const bool clear = build_site_old() ? pending_site_clear(wx, wy)
                                            : armed_.site_fits(ctx_, camera_, wx, wy, !kBuildClickGridOld,
                                                               armed_.build_caster == sim::kNoTarget ? bw : sim::kNoTarget, why);
        if (!clear && why != sim::CmdError::None) world_.report_error(cfg_.human_player, why);
        if (clear && armed_.build_caster != sim::kNoTarget) {
            static const bool kTumorSpreadOld = std::getenv("OMC_TUMOR_SPREAD_OLD") != nullptr;
            const std::uint32_t founded = net_ ? sim::kNoTarget : place_charged_build(bw, wx, wy);
            placed = net_ ? net_send_charged_build(bw, wx, wy) : founded != sim::kNoTarget;
            if (placed && !net_ && armed_.build_transfers_selection && !kTumorSpreadOld) {
                for (std::uint32_t& s : selection_)
                    if (s == bw) s = founded;
                groups_.replace(bw, founded);
            }
        } else if (clear) {
            order_rules_.build_queue.push_back({bw, wx, wy, armed_.proto, armed_.cost, armed_.gas_cost,
                                    armed_.time,
                                    armed_.proto.supply_provides.raw() == 0});
            placed = true;
        }
    }
    if ((placed && (!shift || armed_.build_caster != sim::kNoTarget)) || bw == sim::kNoTarget) {
        armed_.build = false;
        armed_.build_caster = sim::kNoTarget;
    }
}

bool MeleeGame::minimap_place_armed(sim::Fixed wx, sim::Fixed wy, bool queued) {
    static const bool kMinimapWarpOld = std::getenv("OMC_MINIMAP_WARP_OLD") != nullptr;
    if (armed_.warp && !kMinimapWarpOld) {
        human_warp_train(armed_warp_gate(), armed_.warp_unit, wx, wy);
        if (!queued) {
            armed_.clear_warp();
        }
        return true;
    }
    static const bool kMinimapBuildOld = std::getenv("OMC_MINIMAP_BUILD_OLD") != nullptr;
    if (armed_.build && !kMinimapBuildOld) {
        place_pending_build(wx, wy, true, queued);
        return true;
    }
    if (has_pending_ability_cast()) {
        const data::Catalog::Entry* held = cat_ && !sim::SetDown::rally_queue_old() ? cat_->find("CAbil", armed_.cast_abil) : nullptr;
        if (held && held->tag == "CAbilRally") {
            if (!rally_selection(wx, wy, queued)) return true;
            if (queued) armed_.cast_shift_kept = true;
            else cancel_ability_cast();
            cue_confirm_point(float(wx.to_double()), float(wy.to_double()), false);
        } else if (armed_.cast_mode == AbilTargetMode::Point || armed_.cast_mode == AbilTargetMode::UnitOrPoint) {
            const std::uint32_t caster = human_lead_caster();
            if (caster != sim::kNoTarget && is_nova_cast(caster, armed_.cast_abil)) {
                if (launch_nova(caster, wx, wy)) cancel_ability_cast();
            } else if (cast_pending_at_point(wx, wy, queued)) {
                cue_confirm_point(float(wx.to_double()), float(wy.to_double()), false);
            }
        }
        return true;
    }
    if (armed_.land) {
        static const bool kRelocateOld = std::getenv("OMC_ADDON_RELOCATE_OLD") != nullptr;
        if (!kRelocateOld && !armed_.land_addon.empty() && armed_.land_unit < world_.units().size() &&
            world_.unit(armed_.land_unit).alive && !world_.unit(armed_.land_unit).flying) {
            human_relocate_addon(armed_.land_unit, wx, wy, armed_.land_addon);
            armed_.clear_land();
        } else if (armed_.land_unit < world_.units().size() && world_.unit(armed_.land_unit).alive &&
            world_.unit(armed_.land_unit).flying) {
            const std::string land_cmd = armed_.land_addon.empty() ? "land:" : "landaddon:" + armed_.land_addon;
            const bool site = land_site(armed_.land_unit, wx, wy);
            const bool ordered = site && defer_at(armed_.land_unit, land_cmd, wx, wy, queued) ? true
                                 : !armed_.land_addon.empty()
                                     ? human_land_addon(armed_.land_unit, wx, wy, armed_.land_addon)
                                     : land_unit(armed_.land_unit, wx, wy);
            if (ordered) {
                armed_.clear_land();
            }
        }
        return true;
    }
    if (armed_.unload) {
        if (armed_.unload_unit < world_.units().size() && world_.unit(armed_.unload_unit).alive) {
            order_unit(armed_.unload_unit, sim::Order{sim::OrderType::Unload, wx, wy, sim::kNoTarget},
                       queued && !card_queue_rest_old());
        }
        armed_.clear_unload();
        return true;
    }
    if (armed_.defender) {
        if (!defer_at(armed_.liberator, "defender:", wx, wy, queued)) human_siege_defender(armed_.liberator, wx, wy);
        armed_.clear_defender();
        return true;
    }
    if (armed_.root) {
        root_order(wx, wy, queued);
        return true;
    }
    return false;
}

bool MeleeGame::root_order(sim::Fixed wx, sim::Fixed wy, bool queued) {
    std::uint32_t best = sim::kNoTarget;
    double best_d = 0.0;
    for (std::uint32_t id : selection_) {
        if (order_rules_.kept.root_walks.count(id) || !morph_command_allowed(id, armed_.root_abil)) continue;
        const sim::Unit& u = world_.unit(id);
        const double dx = u.x.to_double() - wx.to_double(), dy = u.y.to_double() - wy.to_double();
        const double d = dx * dx + dy * dy;
        if (best == sim::kNoTarget || d < best_d) {
            best = id;
            best_d = d;
        }
    }
    if (best == sim::kNoTarget || !root_site(armed_.root_abil, best, wx, wy)) return false;
    if (defer_at(best, "root:" + armed_.root_abil, wx, wy, queued)) {
    } else if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::RootWalk;
        a.units = {best};
        a.abil = armed_.root_abil;
        a.x = wx;
        a.y = wy;
        act(a);
    } else {
        start_root_walk(best, armed_.root_abil, wx, wy);
    }
    armed_.clear_root();
    return true;
}

bool MeleeGame::cancel_pending_modal() {
    if (has_pending_ability_cast()) { cancel_ability_cast(); return true; }
    if (armed_.root) { armed_.clear_root(); return true; }
    if (hud_ui_.minimap.ping_armed) { hud_ui_.minimap.ping_armed = false; return true; }
    if (armed_.warp) armed_.clear_warp();
    if (armed_.build || armed_.refinery) {
        armed_.build = armed_.refinery = false;
        return true;
    }
    if (armed_.land) { armed_.clear_land(); return true; }
    if (armed_.unload) { armed_.clear_unload(); return true; }
    if (armed_.defender) { armed_.clear_defender(); return true; }
    if (armed_.moving()) {
        armed_.clear_moves();
        return true;
    }
    if (pointer_.dragging) { pointer_.dragging = false; return true; }
    return false;
}

bool MeleeGame::card_smart_click(const std::string& tag, const Control& ctrl, const ScreenPoint& p, bool queued) {
    if (!cat_ || cfg_.human_player < 0) return false;
    sim::Fixed gx, gy;
    if (!ctrl.ground_point(world_, p, gx, gy)) return false;
    auto own = [&](std::uint32_t id) {
        return id < world_.units().size() && world_.unit(id).alive && world_.unit(id).player == cfg_.human_player;
    };
    if (tag == "CAbilHarvest") {
        std::uint32_t node = ctrl.pick_resource(world_, p);
        if (node == sim::kNoTarget)
            for (const Unit& u : world_.units()) {
                if (!u.alive || !u.is_gas || u.player != cfg_.human_player) continue;
                const sim::Fixed r = u.radius + sim::Fixed::from_int(1), dx = u.x - gx, dy = u.y - gy;
                if (dx * dx + dy * dy <= r * r && near_foot_counts(pick_volumes_, u.id)) { node = u.id; break; }
            }
        if (node == sim::kNoTarget || (world_.unit(node).resource_raw && world_.gas_harvest_ordered())) return false;
        ClientAction ga;
        ga.kind = ActionKind::GatherNode;
        ga.target = node;
        ga.flags = std::uint8_t((queued ? 1 : 0) | 16);
        for (std::uint32_t id : selection_)
            if (own(id) && world_.unit(id).is_worker) ga.units.push_back(id);
        if (ga.units.empty()) return false;
        return route_action() ? act(ga) : gather_node(ga);
    }
    if (tag == "CAbilRepair") {
        std::uint32_t t = ctrl.pick_own(world_, p);
        if (t == sim::kNoTarget) t = ctrl.pick_ally(world_, p);
        if (t == sim::kNoTarget) return false;
        bool any = false;
        for (std::uint32_t id : selection_) {
            if (!own(id) || !world_.repair_target_ok(id, t)) continue;
            sim::Order o;
            o.type = sim::OrderType::Repair;
            o.target = t;
            order_unit(id, o, queued);
            any = true;
        }
        return any;
    }
    if (tag == "CAbilRally") {
        return rally_selection(gx, gy, queued);
    }
    if (tag == "CAbilTransport") {
        const std::uint32_t transport = human_lead_caster();
        const std::uint32_t t = ctrl.pick_own(world_, p);
        if (transport == sim::kNoTarget || t == sim::kNoTarget || t == transport) return false;
        const Unit& pu = world_.unit(t);
        if (pu.cargo_size <= 0 || pu.cargo_space > 0) return false;
        static const bool kPickupOld = std::getenv("OMC_TRANSPORT_PICKUP_OLD") != nullptr;
        if (!kPickupOld && world_.unit(transport).speed.raw() > 0) {
            order_unit(transport, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), t}, queued);
            return true;
        }
        order_unit(t, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), transport}, queued);
        return true;
    }
    return false;
}

}

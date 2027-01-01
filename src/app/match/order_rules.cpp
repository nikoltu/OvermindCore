#include "match_internal.hpp"
#include "omc/app/cast_refusal.hpp"
#include "omc/rules/command_gate.hpp"

namespace omc::app {

bool MeleeGame::burrow_command_allowed(std::uint32_t id) const {
    if (!cat_ || id >= world_.units().size()) return true;
    const sim::Unit& u = world_.units()[id];
    if (u.catalog_id.empty()) return true;
    const std::string ab = cat_->burrow_ability(u.catalog_id);
    if (ab.empty()) return true;
    for (const data::Catalog::CommandCardLayout& c : cat_->unit_command_cards(u.catalog_id))
        for (const data::Catalog::CommandCardSlot& sl : c.slots) {
            if (sl.type != "AbilCmd" || sl.ability != ab) continue;
            const std::string req = cat_->button_requirement(sl.ability, sl.command);
            if (req.empty()) return true;
            return data::eval_requirement(*cat_, req, "Use", human_tech_state(id));
        }
    return true;
}

std::vector<std::uint32_t> MeleeGame::selected_burrowers(bool burrowed) const {
    std::vector<std::uint32_t> out;
    if (cfg_.human_player < 0 || !cat_) return out;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.burrowed != burrowed) continue;
        if (world_.is_burrowing(id)) continue;
        if (!cat_->burrow_ability(u.catalog_id).empty()) out.push_back(id);
    }
    return out;
}

std::uint32_t MeleeGame::human_lead_caster() const {
    if (acting_ && lead_override_ < world_.units().size() && world_.units()[lead_override_].alive &&
        world_.units()[lead_override_].player == cfg_.human_player &&
        std::find(selection_.begin(), selection_.end(), lead_override_) != selection_.end())
        return lead_override_;
    if (!acting_) {
        const std::uint32_t lead = armed_.groups.active_lead();
        if (lead < world_.units().size() && world_.units()[lead].alive && world_.units()[lead].player == cfg_.human_player &&
            std::find(selection_.begin(), selection_.end(), lead) != selection_.end())
            return lead;
    }
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (u.alive && u.player == cfg_.human_player) return id;
    }
    return sim::kNoTarget;
}

bool MeleeGame::toggle_autocast(std::uint32_t unit, const std::string& abil_id) {
    if (!cast_policy_ || !cat_) return false;
    if (!cat_->ability_autocast(abil_id).offered) return false;
    if (route_action()) return act(ClientAction{ActionKind::Autocast, {unit}, abil_id});
    return cast_policy_->toggle_autocast(world_, unit, abil_id);
}

bool MeleeGame::autocast_state(std::uint32_t unit, const std::string& abil_id) {
    if (!cast_policy_) return false;
    if (replay_drive_ && !ctx_.match.executing()) return cast_policy_->autocast_peek(world_, unit, abil_id);
    return cast_policy_->autocast_state(world_, unit, abil_id);
}

bool MeleeGame::human_cast(const std::string& abil_id, std::uint32_t target_id) {
    if (!cast_policy_) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::Cast;
        a.units = selection_;
        a.abil = abil_id;
        a.target = target_id;
        return act(a);
    }
    const std::uint32_t caster = human_lead_caster();
    if (caster == sim::kNoTarget) return false;
    if (!cast_policy_->cast_now(world_, caster, abil_id, target_id, cast_queue_now(abil_id))) return false;
    static const bool kSprayUnitOld = std::getenv("OMC_SPRAY_UNIT_OLD") != nullptr;
    if (!kSprayUnitOld && target_id < world_.units().size())
        spawn_effect_doodads(abil_id, world_.units()[target_id].x, world_.units()[target_id].y,
                             world_.units()[caster].player);
    return true;
}

bool MeleeGame::ability_best_unit(const std::string& abil_id) const {
    if (!cat_) return false;
    int own = -1;
    for (const core::XmlNode& n : cat_->resolved("CAbil", abil_id))
        if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == "BestUnit")
            own = n.attr_or("value", "") == "1";
    if (own >= 0) return own == 1;
    const data::Catalog::Entry* e = cat_->find("CAbil", abil_id);
    if (!e) return false;
    if (const std::vector<core::XmlNode>* d = cat_->tag_default_indexed_nodes(e->tag))
        for (const core::XmlNode& n : *d)
            if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == "BestUnit")
                own = n.attr_or("value", "") == "1";
    return own == 1;
}

std::vector<std::uint32_t> MeleeGame::best_unit_target_casters(const std::string& abil_id, sim::Fixed tx,
                                                               sim::Fixed ty) const {
    std::vector<std::uint32_t> out;
    const std::uint32_t lead = human_lead_caster();
    if (lead == sim::kNoTarget) return out;
    out.push_back(lead);
    if (!best_unit_target_pick_ || !cat_ || !ability_best_unit(abil_id)) return out;
    for (std::uint32_t id : selection_) {
        if (id == lead || id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const std::vector<std::string> abils = cat_->array_links("CUnit", u.catalog_id, "AbilArray");
        if (std::find(abils.begin(), abils.end(), abil_id) == abils.end()) continue;
        if (std::find(out.begin(), out.end(), id) != out.end()) continue;
        out.push_back(id);
    }
    auto dist2 = [&](std::uint32_t id) {
        const sim::Unit& u = world_.units()[id];
        const std::int64_t dx = std::int64_t(u.x.raw()) - std::int64_t(tx.raw());
        const std::int64_t dy = std::int64_t(u.y.raw()) - std::int64_t(ty.raw());
        return dx * dx + dy * dy;
    };
    std::stable_sort(out.begin(), out.end(), [&](std::uint32_t a, std::uint32_t b) { return dist2(a) < dist2(b); });
    if (!sim::AbilitySystem::cost_at_order())
        std::stable_partition(out.begin(), out.end(),
                              [&](std::uint32_t id) { return !CastPolicy::pending_cast(world_, id); });
    return out;
}

std::vector<std::uint32_t> MeleeGame::every_unit_target_casters(const std::string& abil_id) const {
    std::vector<std::uint32_t> out;
    if (!every_unit_target_cast_ || !cat_ || ability_best_unit(abil_id)) return out;
    const std::uint32_t lead = human_lead_caster();
    if (lead == sim::kNoTarget) return out;
    out.push_back(lead);
    for (std::uint32_t id : selection_) {
        if (id == lead || id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const std::vector<std::string> abils = cat_->array_links("CUnit", u.catalog_id, "AbilArray");
        if (std::find(abils.begin(), abils.end(), abil_id) == abils.end()) continue;
        if (std::find(out.begin(), out.end(), id) != out.end()) continue;
        out.push_back(id);
    }
    return out;
}

bool MeleeGame::human_cast_target(const std::string& abil_id, std::uint32_t target_id) {
    if (cast_policy_ && route_action()) {
        ClientAction a;
        a.kind = ActionKind::CastTarget;
        a.units = selection_;
        a.abil = abil_id;
        a.target = target_id;
        return act(a);
    }
    if (!cast_policy_ || target_id >= world_.units().size()) return human_cast(abil_id, target_id);
    const std::vector<std::uint32_t> every = every_unit_target_casters(abil_id);
    if (!every.empty()) {
        static const bool kSprayUnitOld = std::getenv("OMC_SPRAY_UNIT_OLD") != nullptr;
        int cast = 0;
        for (std::uint32_t caster : every) {
            if (caster == target_id) continue;
            if (!cast_policy_->cast_now(world_, caster, abil_id, target_id, cast_queue_now(abil_id))) continue;
            ++cast;
            if (!kSprayUnitOld)
                spawn_effect_doodads(abil_id, world_.units()[target_id].x, world_.units()[target_id].y,
                                     world_.units()[caster].player);
        }
        return cast > 0 || report_cast_refusal(world_, cat_, cfg_.human_player, selection_, abil_id, {target_id, false, {}, {}});
    }
    const sim::Unit& t = world_.units()[target_id];
    for (std::uint32_t caster : best_unit_target_casters(abil_id, t.x, t.y)) {
        if (!cast_policy_->cast_now(world_, caster, abil_id, target_id, cast_queue_now(abil_id))) continue;
        static const bool kSprayUnitOld = std::getenv("OMC_SPRAY_UNIT_OLD") != nullptr;
        if (!kSprayUnitOld)
            spawn_effect_doodads(abil_id, world_.units()[target_id].x, world_.units()[target_id].y,
                                 world_.units()[caster].player);
        return true;
    }
    return report_cast_refusal(world_, cat_, cfg_.human_player, selection_, abil_id, {target_id, false, {}, {}});
}

int MeleeGame::human_cast_instant(const std::string& abil_id) {
    const std::uint32_t lead = human_lead_caster();
    if (lead == sim::kNoTarget) return 0;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::CastInstant;
        a.units = selection_;
        a.abil = abil_id;
        action_count_ = -1;
        const bool ok = act(a);
        return action_count_ >= 0 ? action_count_ : (ok ? 1 : 0);
    }
    if (const data::Catalog::Entry* ce = cat_ ? cat_->find("CAbil", abil_id) : nullptr; ce && ce->tag == "CAbilSpecialize" && !std::getenv("OMC_MINE_RESTOCK_OLD"))
        return restock_selection(abil_id);
    const bool best_unit = ability_best_unit(abil_id);
    if (order_rules_.group_self_cast && cat_ && cast_policy_ && group_cast_cell_) {
        std::vector<std::pair<std::uint32_t, std::string>> cell = group_cell_casters(abil_id);
        if (cell.empty()) return human_cast(abil_id, lead) ? 1 : 0;
        if (best_unit && order_rules_.best_unit_pick) {
            std::stable_sort(cell.begin(), cell.end(), [&](const auto& a, const auto& b) {
                return world_.units()[a.first].energy > world_.units()[b.first].energy;
            });
            for (const auto& c : cell)
                if (human_cast_by(c.second, c.first)) return 1;
            return 0;
        }
        if (best_unit) return human_cast(abil_id, lead) ? 1 : 0;
        int cast = 0;
        for (const auto& c : cell)
            if (human_cast_by(c.second, c.first)) ++cast;
        return cast;
    }
    if (!order_rules_.group_self_cast || !cat_ || !cast_policy_ || best_unit) return human_cast(abil_id, lead) ? 1 : 0;
    std::vector<std::uint32_t> casters{lead};
    for (std::uint32_t id : selection_) {
        if (id == lead || id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const std::vector<std::string> abils = cat_->array_links("CUnit", u.catalog_id, "AbilArray");
        if (std::find(abils.begin(), abils.end(), abil_id) == abils.end()) continue;
        casters.push_back(id);
    }
    int cast = 0;
    for (std::uint32_t id : casters)
        if (human_cast_by(abil_id, id)) ++cast;
    return cast;
}

std::vector<std::pair<std::uint32_t, std::string>> MeleeGame::group_cell_casters(const std::string& abil_id) const {
    std::vector<std::pair<std::uint32_t, std::string>> out;
    const std::uint32_t lead = human_lead_caster();
    if (lead == sim::kNoTarget || !cat_) return out;
    const AbilityCardEntry* key = nullptr;
    const std::vector<AbilityCardEntry> lead_entries = selection_ability_entries();
    for (const AbilityCardEntry& e : lead_entries)
        if (e.ability == abil_id && e.card == armed_.card_page && e.slot >= 0) { key = &e; break; }
    if (!key) return out;
    out.push_back({lead, abil_id});
    std::unordered_map<std::string, std::string> by_type;
    for (std::uint32_t id : selection_) {
        if (id == lead || id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const std::string type = card_unit_id(u);
        if (type.empty()) continue;
        auto it = by_type.find(type);
        if (it == by_type.end()) {
            std::string pick;
            for (const AbilityCardEntry& e : build_ability_card_entries(*cat_, type, human_tech_state(id))) {
                if (e.slot != key->slot || e.card != key->card || !e.requirement_met) continue;
                if (e.face != key->face && (key->hotkey.empty() || e.hotkey != key->hotkey)) continue;
                if (ability_target_mode(*cat_, e.ability) != AbilTargetMode::Instant) continue;
                pick = e.ability;
                break;
            }
            it = by_type.emplace(type, pick).first;
        }
        if (!it->second.empty()) out.push_back({id, it->second});
    }
    return out;
}

bool MeleeGame::human_cast_by(const std::string& abil_id, std::uint32_t caster) {
    if (!cast_policy_ || caster >= world_.units().size()) return false;
    if (!cast_policy_->cast_now(world_, caster, abil_id, caster, cast_queue_now(abil_id))) return false;
    static const bool kSprayUnitOld = std::getenv("OMC_SPRAY_UNIT_OLD") != nullptr;
    if (!kSprayUnitOld)
        spawn_effect_doodads(abil_id, world_.units()[caster].x, world_.units()[caster].y, world_.units()[caster].player);
    return true;
}

bool MeleeGame::human_cast_point(const std::string& abil_id, sim::Fixed px, sim::Fixed py) {
    if (!cast_policy_) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::CastPoint;
        a.units = selection_;
        a.abil = abil_id;
        a.x = px;
        a.y = py;
        return act(a);
    }
    const std::vector<std::uint32_t> every = every_unit_target_casters(abil_id);
    if (!every.empty()) {
        int cast = 0;
        for (std::uint32_t caster : every) {
            if (!cast_policy_->cast_now_point(world_, caster, abil_id, px, py, cast_queue_now(abil_id))) continue;
            ++cast;
            spawn_effect_doodads(abil_id, px, py, world_.units()[caster].player);
            cue_ability_placeholder(caster, abil_id, px, py);
        }
        return cast > 0 || report_cast_refusal(world_, cat_, cfg_.human_player, selection_, abil_id, {sim::kNoTarget, true, px, py});
    }
    for (std::uint32_t caster : best_unit_target_casters(abil_id, px, py)) {
        if (!cast_policy_->cast_now_point(world_, caster, abil_id, px, py, cast_queue_now(abil_id))) continue;
        spawn_effect_doodads(abil_id, px, py, world_.units()[caster].player);
        cue_ability_placeholder(caster, abil_id, px, py);
        return true;
    }
    return report_cast_refusal(world_, cat_, cfg_.human_player, selection_, abil_id, {sim::kNoTarget, true, px, py});
}

void MeleeGame::spawn_effect_doodads(const std::string& abil_id, sim::Fixed px, sim::Fixed py, int player) {
    static const bool off = std::getenv("OMC_NO_EFFECT_DOODAD") != nullptr;
    if (off || !cat_ || !models_ || !ui_store_) return;
    std::string eff = cat_->scalar("CAbil", abil_id, "Effect").value_or("");
    if (eff.empty()) eff = abil_id;
    std::string actor = eff;
    bool creates = false;
    if (std::getenv("OMC_NO_EFFECT_ACTORS") == nullptr) {
        for (const data::Catalog::ActorSubscription& s : cat_->actors_on("Effect", eff, "Start"))
            if (s.family == "CActorDoodad" && s.filters.empty()) {
                actor = s.actor;
                creates = true;
                break;
            }
    }
    const std::vector<data::Catalog::ActorRule> rules = cat_->actor_rules(actor, "CActorDoodad");
    if (std::getenv("OMC_NO_EFFECT_ACTORS") != nullptr)
        for (const data::Catalog::ActorRule& r : rules)
            if (r.head == "Effect" && r.subject == eff && r.sub == "Start" && r.verb == "Create" && r.args.empty() && r.target.empty())
                creates = true;
    static const bool no_sound = std::getenv("OMC_NO_EFFECT_SOUND") != nullptr;
    if (!no_sound)
        for (const data::Catalog::ActorRule& r : rules) {
            if (r.head != "Effect" || r.subject != eff || r.sub != "Start" || r.verb != "Create" || r.args.size() != 1) continue;
            std::string sound;
            for (const core::XmlNode& n : cat_->resolved("CActorSound", r.args[0]))
                if (n.name == "Sound") sound = n.attr_or("value", "");
            if (sound.empty()) continue;
            sound_.play_effect(sound);
        }
    if (!creates) return;
    std::string model_id;
    for (const data::Catalog::ActorRule& r : rules) {
        if (r.head != "ActorCreation" || r.verb != "ModelSwap" || r.args.empty()) continue;
        bool ok = true;
        for (const auto& f : r.filters) {
            if (f.first == "!PlayerHasReward") continue;
            ok = false;
        }
        if (ok) { model_id = r.args[0]; break; }
    }
    if (model_id.empty()) return;
    const formats::Model* m = models_->cmodel(*ui_store_, model_id);
    if (!m || m->sequences.empty()) return;
    MatchScene::EffectDoodad d;
    d.model = m;
    d.model_id = model_id;
    d.blend_ms = model_blend_ms(*cat_, model_id);
    const char* names[3] = {"Birth", "Stand", "Death"};
    for (int k = 0; k < 3; ++k) d.seq[k] = render::select_sequence(*m, {names[k]}, 0);
    d.phase = d.seq[0] >= 0 ? 0 : 1;
    d.x = float(px.to_double());
    d.y = float(py.to_double());
    d.z = ground_z_at(d.x, d.y);
    d.yaw = 1.5707963f;
    d.player = player;
    d.serial = ++scene_.fx_serial;
    int standing = 0;
    for (const MatchScene::EffectDoodad& o : scene_.effect_doodads)
        if (o.player == player && o.model_id == model_id && o.phase < 2) ++standing;
    if (standing >= 7)
        for (MatchScene::EffectDoodad& o : scene_.effect_doodads)
            if (o.player == player && o.model_id == model_id && o.phase < 2) {
                o.phase = 2;
                o.time_ms = 0.0f;
                break;
            }
    scene_.effect_doodads.push_back(d);
}

bool MeleeGame::human_cancel_effect(const std::string& abil) {
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::CancelEffect, selection_, abil});
    if (!cat_ || cfg_.human_player < 0) return false;
    const data::Catalog::Entry* ce = cat_->find("CAbil", abil);
    if (!ce || ce->tag.rfind("CAbilEffect", 0) != 0) return false;
    if (route_action()) return act(ClientAction{ActionKind::CancelEffect, selection_, abil});
    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || !effect_cancel_live(id)) continue;
        world_.cancel_channel(id);
        world_.stop_heal(id);
        if (!world_.units()[id].orders.empty() && world_.units()[id].orders.front().type == sim::OrderType::Cast)
            world_.stop(id);
        any = true;
    }
    return any;
}

bool MeleeGame::human_burrow(std::uint32_t id, bool down) {
    if (!cat_ || id >= world_.units().size()) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::Burrow;
        a.units = {id};
        a.flags = down ? 2 : 0;
        return act(a);
    }
    return order_rules_.start_burrow(ctx_, id, down);
}

bool MeleeGame::human_depot(std::uint32_t id, bool down) {
    if (!cat_ || id >= world_.units().size()) return false;
    if (route_action() && world_.units()[id].player == cfg_.human_player) {
        ClientAction a;
        a.kind = ActionKind::Depot;
        a.units = {id};
        a.flags = down ? 2 : 0;
        return act(a);
    }
    return order_rules_.start_depot(ctx_, id, down);
}

bool MeleeGame::human_morph(std::uint32_t caster, const std::string& morph_abil) {
    if (!cat_ || morph_abil.empty() || caster >= world_.units().size() || ability_off(caster, morph_abil)) return false;
    if (route_action()) return act(ClientAction{ActionKind::Morph, {caster}, morph_abil});
    return order_rules_.start_morph(ctx_, caster, morph_abil);
}

void MeleeGame::step_defender_approach() {
    DefenderApproach a;
    for (std::uint32_t id = 0; order_rules_.next_ready_approach(ctx_, id, a); ++id) {
        const int was = cfg_.human_player;
        if (!Match::action_bus_old()) cfg_.human_player = world_.units()[id].player;
        std::vector<sim::Order>& walk = world_.unit(id).orders;
        if (!card_queue_rest_old() && !walk.empty() && walk.front().type == sim::OrderType::Move &&
            walk.front().tx == a.ox && walk.front().ty == a.oy)
            walk.erase(walk.begin());
        else
            walk.clear();
        siege_defender_now(id, a.x, a.y);
        cfg_.human_player = was;
    }
}

int MeleeGame::human_morph_selection(const std::string& morph_abil) {
    if (!cat_ || morph_abil.empty() || cfg_.human_player < 0) return 0;
    if (route_action()) {
        action_count_ = -1;
        const bool ok = act(ClientAction{ActionKind::MorphSelection, selection_, morph_abil});
        return action_count_ >= 0 ? action_count_ : (ok ? 1 : 0);
    }
    int committed = 0;
    for (std::uint32_t id : selection_) {
        if (!morph_command_allowed(id, morph_abil)) continue;
        if (human_morph(id, morph_abil)) ++committed;
    }
    return committed;
}

bool MeleeGame::human_toggle_cloak(const std::string& abil_id, const std::string& command) {
    if (!cat_) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::ToggleCloak, selection_, abil_id, command});
    bool is_cloak = false;
    for (const std::string& beh : cat_->array_links("CAbil", abil_id, "BehaviorArray"))
        if (cat_->cloak_drain(beh)) {
            is_cloak = true;
            break;
        }
    if (!is_cloak) return false;
    if (route_action()) return act(ClientAction{ActionKind::ToggleCloak, selection_, abil_id, command});

    const bool engage = command != "Off";
    static const bool kCoolOld = std::getenv("OMC_CLOAK_COOLDOWN_OLD") != nullptr;

    bool any = false;
    if (cfg_.human_player < 0) return false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        sim::Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player || !u.can_cloak()) continue;
        if (engage) {
            if (u.cloaked) continue;
            const sim::Fixed cost = order_rules_.unit_energy_cost(ctx_, u, abil_id);
            if (u.energy < cost || (!kCoolOld && script_orders_.toggle_cooling(ctx_, id, abil_id))) continue;
            if (!world_.set_cloak(id, true)) continue;
            u.energy = u.energy - cost;
            if (!kCoolOld) script_orders_.cool_toggle(ctx_, id, abil_id);
        } else {
            if (!u.cloaked) continue;
            world_.set_cloak(id, false);
        }
        any = true;
    }
    return any;
}

bool MeleeGame::toggle_plain_behavior(const std::string& abil_id, const std::string& command) {
    static const bool kOld = std::getenv("OMC_CARD_BEHAVIOR_TOGGLE_OLD") != nullptr;
    const data::Catalog::Entry* e = cat_->find("CAbil", abil_id);
    if (kOld || !e || e->tag != "CAbilBehavior" || (command != "On" && command != "Off")) return false;
    const std::vector<std::string> laid = cat_->array_links("CAbil", abil_id, "BehaviorArray");
    if (laid.empty() || std::any_of(laid.begin(), laid.end(), [&](const std::string& b) {
            return cat_->cloak_drain(b) || (!b.empty() && cat_->scalar("CBehavior", b, "Grown"));
        }))
        return false;
    if (route_action()) return act(ClientAction{ActionKind::ToggleWeapon, selection_, abil_id, command});
    const bool on = command == "On";
    bool any = false;
    for (const std::uint32_t id : selection_) {
        if (id >= world_.units().size() || !world_.units()[id].alive || world_.units()[id].player != cfg_.human_player) continue;
        if (ability_off(id, abil_id) || (on && !script_command_open(id, abil_id, command))) continue;
        const ScriptOrders::ScriptCommand order{id, abil_id, e->tag, on ? 0 : 1, sim::kNoTarget, false, {}, {}, false, false, false};
        any = script_orders_.toggle_behavior(ctx_, order_rules_, order).value_or(false) || any;
    }
    return any;
}

bool MeleeGame::human_toggle_weapon(const std::string& abil_id, const std::string& command) {
    if (!cat_ || cfg_.human_player < 0) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::ToggleWeapon, selection_, abil_id, command});
    bool enables_weapon = false;
    for (const std::string& beh : cat_->array_links("CAbil", abil_id, "BehaviorArray"))
        if (!cat_->behavior_weapon_enable(beh).empty()) {
            enables_weapon = true;
            break;
        }
    if (!enables_weapon) return toggle_plain_behavior(abil_id, command);
    if (route_action()) return act(ClientAction{ActionKind::ToggleWeapon, selection_, abil_id, command});

    const bool engage = command != "Off";

    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        sim::Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player || !u.has_toggle_wpn) continue;
        if (engage) {
            if (u.toggle_wpn_on) continue;
            const sim::Fixed cost = order_rules_.unit_energy_cost(ctx_, u, abil_id);
            if (u.energy < cost) continue;
            if (!world_.set_weapon_toggle(id, true)) continue;
            u.energy = u.energy - cost;
        } else {
            if (!u.toggle_wpn_on) continue;
            world_.set_weapon_toggle(id, false);
        }
        any = true;
    }
    return any;
}

bool MeleeGame::human_toggle_creep(const std::string& abil_id, const std::string& command) {
    if (!cat_ || cfg_.human_player < 0) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::ToggleCreep, selection_, abil_id, command});
    bool is_creep_toggle = false;
    for (const std::string& beh : cat_->array_links("CAbil", abil_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        if (cat_->scalar("CBehavior", beh, "Grown")) {
            is_creep_toggle = true;
            break;
        }
    }
    if (!is_creep_toggle) return false;
    if (route_action()) return act(ClientAction{ActionKind::ToggleCreep, selection_, abil_id, command});

    const bool engage = command != "Off";
    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || !u.has_toggle_creep) continue;
        if (engage == u.creep_gen_on) continue;
        if (world_.set_creep_generation(id, engage)) any = true;
        else if (!engage) any = true;
    }
    return any;
}

std::vector<std::string> MeleeGame::unit_attribute_names(const sim::Unit& u) {
    const std::string key = u.catalog_id;
    if (const auto it = attribute_names_.find(key); it != attribute_names_.end()) return it->second;
    static const char* kOrder[] = {"Light", "Armored", "Biological", "Mechanical", "Robotic", "Psionic",
                                   "Massive", "Structure", "Hover", "Heroic", "Summoned"};
    std::vector<std::pair<std::string, bool>> on;
    for (const core::XmlNode& n : cat_->resolved("CUnit", u.catalog_id)) {
        if (n.name != "Attributes") continue;
        const std::string idx = n.attr_or("index", "");
        if (idx.empty()) continue;
        const bool set = n.attr_or("value", "1") != "0";
        bool found = false;
        for (auto& e : on)
            if (e.first == idx) { e.second = set; found = true; }
        if (!found) on.emplace_back(idx, set);
    }
    std::vector<std::string> names;
    for (const char* a : kOrder)
        for (const auto& e : on)
            if (e.second && e.first == a) {
                const std::string* t = cat_->strings().find(std::string("e_unitAttribute") + a);
                names.push_back(t && !t->empty() ? *t : std::string(a));
            }
    attribute_names_[key] = names;
    return names;
}

std::vector<std::uint32_t> MeleeGame::defer_busy(const std::vector<std::uint32_t>& ids, const std::string& cmd, bool shift) {
    if (!shift || card_queue_old() || cfg_.human_player < 0) return ids;
    std::vector<std::uint32_t> now;
    const bool route = route_action();
    ClientAction later;
    later.kind = ActionKind::Deferred;
    later.abil = cmd;
    const std::uint32_t k = route ? 0 : world_.intern_deferred(cmd);
    for (std::uint32_t id : ids) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.unit(id);
        const bool idle = u.orders.empty() && !world_.orders_parked(id) && (!route || card_queue_rest_old());
        if (!u.alive || u.player != cfg_.human_player || idle) {
            now.push_back(id);
            continue;
        }
        if (route) {
            later.units.push_back(id);
            continue;
        }
        sim::Order o;
        o.type = sim::OrderType::Deferred;
        o.ability = k;
        world_.issue(id, o, true);
    }
    if (route && !later.units.empty()) act(later);
    return now;
}

void MeleeGame::run_deferred(std::uint32_t id, const std::string& cmd) {
    if (id >= world_.units().size() || !world_.unit(id).alive) return;
    struct Owner {
        int& slot;
        int was;
        Owner(int& s, int to) : slot(s), was(s) { slot = to; }
        ~Owner() { slot = was; }
    } owner(cfg_.human_player, Match::action_bus_old() ? cfg_.human_player : world_.unit(id).player);
    const std::size_t colon = cmd.find(':');
    const std::string verb = cmd.substr(0, colon), arg = colon == std::string::npos ? std::string() : cmd.substr(colon + 1);
    if (verb == "morph") {
        const std::vector<std::uint32_t> keep = selection_;
        selection_ = {id};
        human_morph_selection(arg);
        selection_ = keep;
    } else if (verb == "burrow") {
        if (arg == "down" && burrow_command_allowed(id)) human_burrow(id, true);
        else if (arg == "up") human_burrow(id, false);
    } else if (verb == "depot") {
        human_depot(id, arg == "down");
    } else if (verb == "scriptmorph") {
        std::vector<sim::Order> rest;
        rest.swap(world_.unit(id).orders);
        script_morph_order(id, arg, false);
        world_.resume_orders(id, std::move(rest));
    } else if (verb == "hold") {
        world_.issue(id, sim::Order{sim::OrderType::HoldPosition});
    } else {
        run_card_deferred(id, verb, arg);
    }
}

bool MeleeGame::human_salvage(const std::string& abil_id) {
    if (!cat_ || cfg_.human_player < 0) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::Salvage, selection_, abil_id});
    const data::Catalog::SalvageSpec sp = cat_->salvage_spec(abil_id);
    if (!sp.found || (sp.mineral_frac <= 0 && sp.gas_frac <= 0)) return false;
    if (route_action()) return act(ClientAction{ActionKind::Salvage, selection_, abil_id});

    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        sim::Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.salvage_timer.raw() > 0) continue;
        if (world_.cargo_used(id) > 0) continue;
        const data::UnitCost c = data::unit_cost(*cat_, u.catalog_id);
        const int32_t rm = int32_t(double(c.minerals) * sp.mineral_frac);
        const int32_t rg = int32_t(double(c.gas) * sp.gas_frac);
        if (world_.begin_salvage(id, sim::Fixed::from_double(sp.delay), rm, rg)) any = true;
    }
    return any;
}

bool MeleeGame::human_merge() {
    if (!cat_) return false;
    if (route_action()) return act(ClientAction{ActionKind::Merge, selection_});
    const std::vector<std::uint32_t> tem = selected_merge_templar();
    if (tem.size() < 2) return false;
    static const bool kPairsOld = std::getenv("OMC_MERGE_PAIRS_OLD") != nullptr;
    if (kPairsOld) {
        const std::uint32_t hi = tem[tem.size() - 1];
        const std::uint32_t lo = tem[tem.size() - 2];
        const std::string abil = cat_->merge_ability(world_.unit(lo).catalog_id);
        const auto ms = cat_->merge_spec(abil);
        if (!ms || ms->target.empty()) return false;
        const std::int32_t proto = world_.add_spawn_proto(make_unit(*cat_, ms->target, cfg_.human_player));
        world_.merge_units(lo, hi, proto, sim::Fixed::from_double(ms->time));
        return true;
    }
    std::vector<bool> paired(tem.size(), false);
    bool any = false;
    for (std::size_t i = 0; i < tem.size(); ++i) {
        if (paired[i]) continue;
        const sim::Unit& a = world_.unit(tem[i]);
        std::size_t best = tem.size();
        std::int64_t best_d2 = 0;
        for (std::size_t j = i + 1; j < tem.size(); ++j) {
            if (paired[j]) continue;
            const sim::Unit& b = world_.unit(tem[j]);
            const std::int64_t dx = std::int64_t(a.x.raw()) - b.x.raw(), dy = std::int64_t(a.y.raw()) - b.y.raw();
            const std::int64_t d2 = dx * dx + dy * dy;
            if (best == tem.size() || d2 < best_d2) { best = j; best_d2 = d2; }
        }
        if (best == tem.size()) break;
        const std::string abil = cat_->merge_ability(a.catalog_id);
        const auto ms = cat_->merge_spec(abil);
        if (!ms || ms->target.empty()) continue;
        const std::int32_t proto = world_.add_spawn_proto(make_unit(*cat_, ms->target, cfg_.human_player));
        if (!world_.merge_units(tem[i], tem[best], proto, sim::Fixed::from_double(ms->time))) continue;
        paired[i] = paired[best] = true;
        any = true;
    }
    return any;
}

void MeleeGame::wire_cast_folds() {
    mission_view_.hooks.book_ability = [this](std::uint32_t id, const std::string& abil) {
        if (cast_policy_ && id < world_.units().size()) cast_policy_->book(world_, world_.units()[id].catalog_id, abil);
    };
    if (!cast_policy_) return;
    if (OMC_ENV_ONCE("OMC_ABILITY_GAP_LIST")) cast_policy_->list_gaps();
    order_rules_.gate_tech = GateTech{};
    cast_policy_->set_button_gate([this](std::uint32_t caster, const std::string& req) {
        if (!cat_ || caster >= world_.units().size()) return true;
        const PlayerView view(ctx_, world_.units()[caster].player);
        const auto passes = [&](const data::TechState& st) {
            return data::eval_requirement(*cat_, req, "Use", st) && !data::requirement_hidden(*cat_, req, st);
        };
        if (const std::uint64_t epoch = cast_policy_->gate_epoch()) return passes(order_rules_.gate_tech_state(ctx_, epoch, caster));
        return passes(tech_state_of(world_.units()[caster].player, caster));
    });
    static const bool kCommandOld = std::getenv("OMC_CAST_COMMAND_GATE_OLD") != nullptr;
    static const bool kForbiddenOld = std::getenv("OMC_SCRIPT_FORBIDDEN_OLD") != nullptr;
    if (!kCommandOld)
        cast_policy_->set_command_gate([this](std::uint32_t caster, const std::string& abil, const std::string& command) {
            if (script_orders_.depth > 0 && !kForbiddenOld) return true;
            return caster >= world_.units().size() || rules::command_allowed(world_, world_.units()[caster].player, abil, command);
        });
    static const bool kGroundOld = std::getenv("OMC_CAST_GROUND_EFFECT_OLD") != nullptr;
    if (!kGroundOld)
        cast_policy_->set_cast_listener([this](std::uint32_t caster, const std::string& abil, sim::Fixed x, sim::Fixed y) {
            const std::int32_t owner = world_.units()[caster].player;
            if (cfg_.human_player >= 0 && !world_.are_allied(owner, cfg_.human_player) && !world_.point_visible_to(cfg_.human_player, x, y)) return;
            spawn_effect_doodads(abil, x, y, owner);
            if (owner == cfg_.human_player) cue_ability_placeholder(caster, abil, x, y);
        });
    cast_policy_->set_toggle_caster([this](std::uint32_t caster, const std::string& abil) {
        if (ctx_.match.is_human(world_.units()[caster].player) || ScriptOrders::toggled_on(ctx_, caster, abil)) return false;
        return script_ability_order(caster, abil, 0, sim::kNoTarget, false, {}, {}, false);
    });
    cast_policy_->set_button_reader([this](std::uint32_t caster, const std::string& abil, const std::string& command, const std::string& req) {
        if (!cat_ || caster >= world_.units().size()) return req;
        const PlayerView view(ctx_, world_.units()[caster].player);
        return cat_->layered_on() ? cat_->button_requirement(abil, command) : req;
    });
    cast_policy_->set_cooldown_fold([this](std::int32_t player, const std::string& abil, sim::Fixed base) {
        const double b = base.to_double();
        double v = player_abil_field(player, abil, "Cost[0].Cooldown.TimeUse", b);
        v = player_abil_field(player, abil, "Cost.Cooldown.TimeUse", v);
        return v == b ? base : sim::Fixed::from_double(v);
    });
    cast_policy_->set_book_listener([this](const std::string& unit_type, const std::string& abil) {
        LogRecorder* rec = ctx_.match.recorder();
        if (!rec) return;
        ReplayNote n;
        n.kind = abil.empty() ? NoteKind::BookAutocast : NoteKind::Book;
        n.unit_type = unit_type;
        n.abil = abil;
        rec->add_note(world_.tick(), -1, std::move(n));
    });
    ctx_.match.autocast_primed() = 0;
    if (!OMC_ENV_ONCE("OMC_AUTOCAST_FIRST_OLD"))
        world_.set_autocast_first([this](std::uint32_t id) {
            return cast_policy_ && (!replay_drive_ || replay_.exact_now) && id < world_.units().size() &&
                   ctx_.match.autocasts(world_.units()[id].player) && cast_policy_->autocast_due(world_, id);
        });
    world_.set_autocast_holds([this](std::uint32_t id) {
        return cast_policy_ && (!replay_drive_ || replay_.exact_now) && id < world_.units().size() &&
               ctx_.match.autocasts(world_.units()[id].player) && cast_policy_->autocast_holds(world_, id);
    });
    world_.set_cast_cooldown_fold([this](const sim::Unit& u, std::int32_t ability, sim::Fixed base) {
        if (!cast_policy_) return base;
        const std::string& abil = cast_policy_->abil_of_effect(ability);
        return abil.empty() ? base : cast_policy_->player_cooldown(world_, u.id, abil, base);
    });
    cast_policy_->set_upgrades(ctx_.research ? ctx_.research->upgrades() : nullptr);
    sim::RuleAccess::set_cast_variant(world_, [this](const sim::Unit& u, std::int32_t ability) {
        return cast_policy_ ? cast_policy_->cast_variant(world_, u, ability) : ability;
    });
    if (!spell_energy_fields_old())
        sim::RuleAccess::set_cast_energy_fold(world_, [this](const sim::Unit& u, std::int32_t ability, sim::Fixed base) {
            const data::UpgradeCatalog* up = ctx_.research ? ctx_.research->upgrades() : nullptr;
            if (!cast_policy_ || !up) return base;
            const std::string& abil = cast_policy_->abil_of_effect(ability);
            return abil.empty() ? base : fold_energy_cost(*up, world_.researched(u.player), abil, base);
        });
}

bool MeleeGame::human_siege_defender(std::uint32_t caster, sim::Fixed cx, sim::Fixed cy) {
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::SiegeDefender;
        a.units = {caster};
        a.x = cx;
        a.y = cy;
        return act(a);
    }
    static const bool kDefenderCueOld = std::getenv("OMC_DEFENDER_CUE_OLD") != nullptr;
    order_rules_.kept.defender_approach.erase(caster);
    if (order_rules_.defender_range && cat_ && caster < world_.units().size()) {
        const sim::Unit& u = world_.units()[caster];
        const std::int32_t mp = order_rules_.morph_as_player >= 0 ? order_rules_.morph_as_player : cfg_.human_player;
        if (!u.alive || u.player != mp) return false;
        const char* const target_abil = "LiberatorAGTarget";
        const double base = cat_->scalar_num("CAbil", target_abil, "Range").value_or(0.0);
        const double r = player_abil_field(u.player, target_abil, "Range[0]", base);
        if (r > 0.0) {
            const sim::Fixed range = sim::Fixed::from_double(r);
            const sim::Fixed dx = cx - u.x, dy = cy - u.y;
            const sim::Fixed reach = range + u.radius;
            if (dx * dx + dy * dy > reach * reach) {
                world_.issue(caster, sim::Order{sim::OrderType::Move, cx, cy, sim::kNoTarget});
                if (world_.units()[caster].orders.empty()) return false;
                const sim::Order& o = world_.units()[caster].orders.front();
                order_rules_.kept.defender_approach[caster] = DefenderApproach{cx, cy, range, o.tx, o.ty};
                if (!kDefenderCueOld) cue_confirm_point(float(cx.to_double()), float(cy.to_double()), false);
                return true;
            }
        }
    }
    const bool placed = siege_defender_now(caster, cx, cy);
    if (placed && !kDefenderCueOld) cue_confirm_point(float(cx.to_double()), float(cy.to_double()), false);
    return placed;
}

bool MeleeGame::siege_defender_now(std::uint32_t caster, sim::Fixed cx, sim::Fixed cy) {
    const std::string from = caster < world_.units().size() ? world_.units()[caster].catalog_id : std::string();
    if (!human_morph(caster, "LiberatorMorphtoAG")) return false;
    sim::Fixed zone_radius = sim::Fixed::from_int(5);
    if (cat_)
        if (const auto area = cat_->effect_enum_area("LiberatorTargetMorphSearchArea"); area && area->radius > 0.0)
            zone_radius = sim::Fixed::from_double(area->radius);
    world_.set_zone(caster, cx, cy, zone_radius);
    if (scene_.zone_markers) scene_.zone_marker[caster] = {scene_.zone_marker_of(ctx_, from), world_.tick()};
    if (std::getenv("OMC_MORPH_TRACE"))
        std::fprintf(stderr, "[morph] zone of %s at (%.2f, %.2f): marker '%s'\n", from.c_str(), cx.to_double(), cy.to_double(),
                     scene_.zone_markers ? scene_.zone_marker[caster].first.c_str() : "(off)");
    return true;
}

void OrderRules::find_producer(const MatchContext& ctx, std::uint32_t depot) {
    if (producer != sim::kNoTarget &&
        (producer >= ctx.world.units().size() || !ctx.world.unit(producer).alive))
        producer = sim::kNoTarget;

    if (producer == sim::kNoTarget) {
        for (const Unit& u : ctx.world.units())
            if (u.alive && u.player == ctx.cfg.human_player && u.speed.raw() == 0 &&
                !u.constructing && u.id != depot && u.supply_provides.raw() == 0) {
                producer = u.id;
                producer_pending = false;
                break;
            }
    }
}

}

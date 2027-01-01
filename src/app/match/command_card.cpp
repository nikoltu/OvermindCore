#include "match_internal.hpp"
#include "omc/rules/command_gate.hpp"

namespace omc::app {

MeleeCommandContext MeleeGame::command_context() {
    MeleeCommandContext ctx;
    bool cocoon_lead = false;
    if (cat_)
        if (auto ic = cat_->button_icon("Cancel")) ctx.cancel_icon = std::move(*ic);
    if (cfg_.human_player < 0) return ctx;
    for (std::uint32_t id : selection_)
        if (id < world_.units().size() && world_.unit(id).alive &&
            world_.unit(id).player == cfg_.human_player) {
            const sim::Unit& u = world_.unit(id);
            if (u.commandable) ctx.commandable_selected = true;
            static const bool kLiftedOld = std::getenv("OMC_UNIV_FALLBACK_OLD") != nullptr;
            if (!kLiftedOld && u.flying && u.speed_air.raw() > 0) {
                ctx.commandable_selected = true;
                ctx.mobile_selected = true;
                ctx.combat_selected = true;
            }
            if (u.speed.raw() != 0) {
                ctx.mobile_selected = true;
                if (id < layout_.unit_type.size() && layout_.unit_type[id] == "SCV")
                    ctx.worker_selected = true;
                else
                    ctx.combat_selected = true;
            } else if (u.supply_provides.raw() > 0) {
                ctx.town_hall_selected = true;
            }
        }
    static const bool kUnivOld = std::getenv("OMC_UNIV_FALLBACK_OLD") != nullptr;
    static const bool kOpenerKeysOld = std::getenv("OMC_OPENER_KEYS_OLD") != nullptr;
    ctx.opener_keys_old = kOpenerKeysOld;
    if (cat_ && !selection_.empty()) {
        const std::uint32_t lead = selection_.front();
        if (lead < world_.units().size() && world_.unit(lead).alive &&
            !world_.unit(lead).catalog_id.empty()) {
            ctx.authored_layout = !kUnivOld;
            auto take = [&](const data::Catalog::CommandCardSlot& sl,
                            MeleeCommandContext::UniversalCell& cell) {
                if (sl.row < 0 || sl.col < 0) return;
                const int slot = sl.row * CommandCard::kCols + sl.col;
                if (slot < 0 || slot >= CommandCard::kSlots) return;
                cell.slot = slot;
                if (auto ic = cat_->button_icon(sl.face)) cell.icon = std::move(*ic);
                if (auto nm = cat_->button_display_name(sl.face)) cell.name = std::move(*nm);
                if (auto hk = cat_->button_hotkey(sl.face, sl.row, sl.col)) cell.hotkey = std::move(*hk);
            };
            const sim::Unit& lead_u = world_.unit(lead);
            std::string lead_id = card_unit_id(lead_u);
            if (lead_u.burrowed && lead_id == lead_u.catalog_id) {
                const std::string var = cat_->burrowed_variant(lead_id);
                if (!var.empty()) lead_id = var;
            }
            const std::string burrow_ab = cat_->burrow_ability(lead_id);
            const std::string unburrow_ab = cat_->unburrow_ability(lead_id);
            std::string liftoff_ab = cat_->liftoff_ability(lead_id);
            if (liftoff_ab.empty() && lead_id != lead_u.catalog_id) liftoff_ab = cat_->land_ability(lead_id);
            const std::string unload_ab = cat_->transport_ability(lead_id);
            const std::string merge_ab = cat_->merge_ability(lead_id);
            bool attack_acquire = false;
            static const bool kVerbFaceOld = std::getenv("OMC_VERB_FACE_OLD") != nullptr;
            auto abil_class = [&](const std::string& ab) {
                const data::Catalog::Entry* ae = cat_->find("CAbil", ab);
                return ae ? ae->tag : std::string();
            };
            static const bool kStopArrayOld = std::getenv("OMC_CARD_ABILARRAY_OLD") != nullptr;
            const std::vector<std::string> carried =
                kStopArrayOld ? std::vector<std::string>{} : cat_->array_links("CUnit", lead_id, "AbilArray");
            auto carries = [&](const std::string& ab) {
                return carried.empty() || std::find(carried.begin(), carried.end(), ab) != carried.end();
            };
            for (const data::Catalog::CommandCardLayout& c : cat_->unit_command_cards(lead_id)) {
                if (c.index != 0) continue;
                for (const data::Catalog::CommandCardSlot& sl : c.slots) {
                    if (sl.type != "AbilCmd") continue;
                    if (sl.face == "Move") take(sl, ctx.univ_move);
                    else if (sl.face == "Stop") {
                        if (carries(sl.ability)) take(sl, ctx.univ_stop);
                    }
                    else if (sl.face == "MoveHoldPosition") take(sl, ctx.univ_hold);
                    else if (sl.face == "Attack" || sl.face == "AttackWorker" ||
                             (sl.face == "AttackBuilding" && !OMC_ENV_ONCE("OMC_ATTACK_UNIT_CLICK_OLD")))
                        take(sl, ctx.univ_attack);
                    else if (sl.face == "AcquireMove" && ctx.univ_attack.slot < 0 && !kUnivOld) {
                        take(sl, ctx.univ_attack);
                        attack_acquire = true;
                    }
                    else if (!kVerbFaceOld && ctx.univ_attack.slot < 0 && sl.command == "Execute" &&
                             abil_class(sl.ability) == "CAbilAttack")
                        take(sl, ctx.univ_attack);
                    else if (!kVerbFaceOld && ctx.univ_stop.slot < 0 && sl.command == "Stop" &&
                             abil_class(sl.ability) == "CAbilStop") {
                        if (carries(sl.ability)) take(sl, ctx.univ_stop);
                    }
                    else if (sl.face == "MovePatrol") take(sl, ctx.univ_patrol);
                    else if (!burrow_ab.empty() && sl.ability == burrow_ab) take(sl, ctx.univ_burrow);
                    else if (!unburrow_ab.empty() && sl.ability == unburrow_ab)
                        take(sl, ctx.univ_unburrow);
                    else if (!liftoff_ab.empty() && sl.ability == liftoff_ab)
                        take(sl, ctx.univ_liftoff);
                    else if (!unload_ab.empty() && sl.ability == unload_ab && (sl.command.rfind("Load", 0) != 0 || data::unload_card_old())) take(sl, ctx.univ_unload);
                    else if (!merge_ab.empty() && sl.ability == merge_ab) take(sl, ctx.univ_merge);
                }
            }
            if (!kUnivOld) {
                const sim::Unit& lu = world_.unit(lead);
                const bool moves = (lu.speed.raw() != 0 || (lu.flying && lu.speed_air.raw() > 0)) &&
                                   (!lu.burrowed || lu.can_burrow_move);
                if (!moves) ctx.univ_move.slot = ctx.univ_patrol.slot = ctx.univ_hold.slot = -1;
                if (!moves && attack_acquire) ctx.univ_attack.slot = -1;
                static const bool kImmobileAttackOld = std::getenv("OMC_IMMOBILE_ATTACK_OLD") != nullptr;
                if (!kImmobileAttackOld && !moves && cat_->array_links("CUnit", lead_id, "WeaponArray").empty())
                    ctx.univ_attack.slot = -1;
                if (lu.burrowed && !lu.can_burrow_attack && !lu.can_burrow_move) ctx.univ_attack.slot = -1;
            }
            if (!cocoon_of(lead_u).empty()) {
                for (const data::Catalog::CommandCardLayout& c : cat_->unit_command_cards(lead_id))
                    for (const data::Catalog::CommandCardSlot& sl : c.slots)
                        if (sl.type == "AbilCmd" && sl.face == "Attack" && !carries(sl.ability)) ctx.univ_attack.slot = -1;
                cocoon_lead = true;
            }
        }
    }
    ctx.cancellable_selected = selected_constructing_building() != sim::kNoTarget ||
                               selected_training_producer() != sim::kNoTarget || !selected_cancel_eggs().empty();
    ctx.producer_built = order_rules_.producer != sim::kNoTarget;
    const int bank = world_.player(cfg_.human_player).minerals;
    ctx.can_afford_producer = bank >= order_rules_.build.producer_cost &&
                              world_.player(cfg_.human_player).gas >= order_rules_.build.producer_gas;
    ctx.can_afford_supply = bank >= order_rules_.build.supply_cost;
    if (ctx.worker_selected && !ctx.town_hall_selected && cat_ &&
        size_t(cfg_.human_player) < layout_.players.size()) {
        ctx.worker_gas_selected = true;
        ctx.refinery_name = human_gas_structure();
        ctx.can_afford_refinery = bank >= data::unit_cost(*cat_, ctx.refinery_name).minerals;
        ctx.worker_expand_selected = true;
        ctx.town_hall_name = human_town_hall();
        ctx.can_afford_town_hall = bank >= data::unit_cost(*cat_, ctx.town_hall_name).minerals;
    }
    if (ctx.worker_selected && !ctx.town_hall_selected && ctx.producer_built && cat_) {
        ctx.worker_starport_selected = true;
        const data::UnitCost sc = data::unit_cost(*cat_, "Starport");
        ctx.can_afford_starport = bank >= sc.minerals && world_.player(cfg_.human_player).gas >= sc.gas;
    }
    if (ctx.worker_selected && !ctx.town_hall_selected && cat_ && human_is_protoss()) {
        ctx.worker_pylon_selected = true;
        ctx.can_afford_pylon = bank >= data::unit_cost(*cat_, "Pylon").minerals;
        ctx.worker_gateway_selected = true;
        ctx.can_afford_gateway = bank >= data::unit_cost(*cat_, "Gateway").minerals;
    }
    if (cat_) ctx.can_afford_factory = bank >= data::unit_cost(*cat_, "Factory").minerals;
    if (cat_) ctx.can_afford_engbay = bank >= data::unit_cost(*cat_, "EngineeringBay").minerals;
    static const bool kLiberatorOpenerOld = std::getenv("OMC_LIBERATOR_OPENER_OLD") != nullptr;
    if (cat_ && kLiberatorOpenerOld) {
        if (selected_liberator() != sim::kNoTarget) ctx.liberator_selected = true;
        if (selected_liberator_ag() != sim::kNoTarget) ctx.liberator_ag_selected = true;
    }
    if (cat_ && selected_merge_templar().size() >= 2) ctx.templar_merge_selected = true;
    if (cat_) {
        const std::vector<std::uint32_t> surfaced = selected_burrowers(false);
        if (!surfaced.empty() && !cocoon_lead) ctx.burrow_selected = true;
        if (!selected_burrowers(true).empty() && !cocoon_lead) ctx.unburrow_selected = true;
        ctx.burrow_requirement_met = surfaced.empty();
        for (std::uint32_t id : surfaced)
            if (burrow_command_allowed(id)) { ctx.burrow_requirement_met = true; break; }
    }
    if (cat_) {
        if (const std::uint32_t lid = selected_liftoff_structure(false); lid != sim::kNoTarget) {
            ctx.liftoff_selected = true;
            ctx.liftoff_busy = liftoff_busy(lid);
        }
        if (selected_liftoff_structure(true) != sim::kNoTarget) ctx.land_selected = true;
    }
    if (cat_) {
        static const bool kDepotDupOld = std::getenv("OMC_DEPOT_LOWER_DUP_OLD") != nullptr;
        auto authored_cell = [&](const std::string& unit_id, const char* face) {
            const std::string ab = cat_->morph_button_ability(unit_id, face);
            if (ab.empty()) return -1;
            for (const data::Catalog::CommandCardLayout& c : cat_->unit_command_cards(unit_id))
                for (const data::Catalog::CommandCardSlot& sl : c.slots)
                    if (c.index == 0 && sl.type == "AbilCmd" && sl.ability == ab && sl.row >= 0 && sl.col >= 0)
                        return sl.row * CommandCard::kCols + sl.col;
            return -1;
        };
        auto lowered_form = [&](const sim::Unit& du) {
            const auto ms = cat_->morph_spec(cat_->depot_lower_ability(du.catalog_id));
            return ms && !ms->target.empty() ? ms->target : du.catalog_id;
        };
        if (const std::uint32_t d = selected_depot(false); d != sim::kNoTarget) {
            ctx.depot_lower_selected = true;
            if (!kDepotDupOld) {
                ctx.depot_lower_slot = authored_cell(card_unit_id(world_.unit(d)), "Lower");
                if (auto ic = cat_->button_icon("Lower"); ic && ctx.depot_lower_slot >= 0) ctx.depot_lower_icon = *ic;
                if (auto n = cat_->button_display_name("Lower")) ctx.depot_lower_name = *n;
                if (auto h = cat_->button_hotkey("Lower")) ctx.depot_lower_hotkey = *h;
            }
        }
        if (const std::uint32_t d = selected_depot(true); d != sim::kNoTarget) {
            ctx.depot_raise_selected = true;
            if (!kDepotDupOld) {
                ctx.depot_raise_slot = authored_cell(lowered_form(world_.unit(d)), "Raise");
                if (auto ic = cat_->button_icon("Raise"); ic && ctx.depot_raise_slot >= 0) ctx.depot_raise_icon = *ic;
                if (auto n = cat_->button_display_name("Raise")) ctx.depot_raise_name = *n;
                if (auto h = cat_->button_hotkey("Raise")) ctx.depot_raise_hotkey = *h;
            }
        }
    }
    if (selected_loaded_transport() != sim::kNoTarget) ctx.transport_unload_selected = true;
    static const bool kLiteralNamesOld = std::getenv("OMC_CARD_LITERAL_NAMES_OLD") != nullptr;
    ctx.literal_names_old = kLiteralNamesOld;
    return ctx;
}

float MeleeGame::card_cooldown_shown(const std::string& abil_id) const {
    if (!cast_policy_ || !cat_) return 0.0f;
    static const bool kCdMaxOld = std::getenv("OMC_CARD_COOLDOWN_MAX_OLD") != nullptr;
    float soonest = -1.0f;
    if (!kCdMaxOld)
        for (std::uint32_t sid : selection_) {
            if (sid >= world_.units().size()) continue;
            const sim::Unit& su = world_.units()[sid];
            if (!su.alive || su.catalog_id.empty()) continue;
            if (!hud_catalog_.unit(*cat_, su.catalog_id).has_ability(abil_id)) continue;
            const float f = cast_policy_->cooldown_fraction(world_, sid, abil_id);
            if (soonest < 0.0f || f < soonest) soonest = f;
        }
    if (soonest >= 0.0f) return soonest;
    float worst = 0.0f;
    for (std::uint32_t sid : selection_) {
        const float f = cast_policy_->cooldown_fraction(world_, sid, abil_id);
        if (f > worst) worst = f;
    }
    return worst;
}

std::vector<AbilityCardEntry> MeleeGame::selection_ability_entries() const {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_) return {};
    const std::uint32_t lead = human_lead_caster();
    if (lead == sim::kNoTarget) return {};
    const std::string type = card_unit_id(world_.units()[lead]);
    if (type.empty()) return {};
    std::vector<AbilityCardEntry> out =
        build_ability_card_entries(*cat_, type, human_tech_state(lead));
    out.erase(std::remove_if(out.begin(), out.end(),
                             [&](const AbilityCardEntry& e) { return !rules::command_allowed(world_, cfg_.human_player, e.ability, e.command); }),
              out.end());
    if (lead < world_.units().size()) {
        const std::vector<std::uint32_t> hold = world_.passengers(lead);
        auto passenger_can_use = [&](const std::string& abil) {
            const auto target = cat_->ability_redirect_target(abil);
            if (!target) return false;
            for (std::uint32_t pid : hold) {
                if (pid >= world_.units().size() || !world_.units()[pid].alive) continue;
                for (const auto& ac : cat_->unit_ability_commands(world_.units()[pid].catalog_id))
                    if (ac.first == *target) return true;
            }
            return false;
        };
        static const bool kSetCellOld = std::getenv("OMC_ABILSET_CELL_OLD") != nullptr;
        auto set_key = [&](const std::string& set, int slot) {
            return kSetCellOld ? set : set + "@" + std::to_string(slot);
        };
        std::vector<std::string> settled;
        std::vector<AbilityCardEntry> kept;
        kept.reserve(out.size());
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto set = cat_->ability_set_id(out[i].ability);
            if (!set) { kept.push_back(out[i]); continue; }
            const std::string key = set_key(*set, out[i].slot);
            if (std::find(settled.begin(), settled.end(), key) != settled.end()) continue;
            std::size_t pick = i;
            for (std::size_t j = i; j < out.size(); ++j) {
                const auto other = cat_->ability_set_id(out[j].ability);
                if (!other || set_key(*other, out[j].slot) != key) continue;
                if (passenger_can_use(out[j].ability)) { pick = j; break; }
            }
            settled.push_back(key);
            kept.push_back(out[pick]);
        }
        out = std::move(kept);
    }
    static const bool kUnpoweredHideOld = std::getenv("OMC_UNPOWERED_HIDE_OLD") != nullptr;
    if (kUnpoweredHideOld)
        out.erase(std::remove_if(out.begin(), out.end(),
                                 [&](const AbilityCardEntry& e) {
                                     return unpowered_offer_blocked(lead, e.ability);
                                 }),
                  out.end());
    else
        for (AbilityCardEntry& e : out)
            if (unpowered_offer_blocked(lead, e.ability) && !group_research_open(lead, e.ability)) e.requirement_met = false;
    for (AbilityCardEntry& e : out)
        if (e.command != "Cancel" && morph_start_blocked(lead, e.ability)) e.requirement_met = false;
    if (!card_unit_allow_old())
        for (AbilityCardEntry& e : out) {
            if (e.command == "Cancel") continue;
            const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
            if (!ce || ce->tag != "CAbilResearch") continue;
            const std::string upgrade = cat_->research_slot_upgrade(e.ability, e.command);
            if (!upgrade.empty() && !card_unit_allowed(upgrade)) e.requirement_met = false;
        }
    if (!card_unit_allow_old())
        for (AbilityCardEntry& e : out) {
            if (e.command == "Cancel") continue;
            const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
            if (!ce || (ce->tag != "CAbilMorph" && ce->tag != "CAbilMorphPlacement")) continue;
            const auto ms = cat_->morph_spec(e.ability);
            if (ms && !ms->target.empty() && !card_unit_allowed(ms->target)) e.requirement_met = false;
        }
    static const bool kMergeSingleOld = std::getenv("OMC_ARCHON_WARP_SINGLE_OLD") != nullptr;
    if (!kMergeSingleOld) {
        const std::string merge_ab = cat_->merge_ability(world_.units()[lead].catalog_id);
        if (!merge_ab.empty() && selected_merge_templar().size() < 2)
            for (AbilityCardEntry& e : out)
                if (e.ability == merge_ab) e.requirement_met = false;
    }
    static const bool return_always = [] { const char* e = std::getenv("OMC_RETURN_CARGO_ALWAYS"); return e && e[0] == '1'; }();
    if (!return_always) {
        bool any_carry = false;
        for (std::uint32_t id : selection_)
            if (id < world_.units().size() && world_.units()[id].alive && world_.units()[id].carrying > 0) any_carry = true;
        if (!any_carry)
            out.erase(std::remove_if(out.begin(), out.end(),
                                     [&](const AbilityCardEntry& e) {
                                         return e.command == "Return" && cat_->is_harvest_ability(e.ability);
                                     }),
                      out.end());
    }
    if (lead < world_.units().size() && mission_view_.hooks.room.hidden_abilities.count(std::int64_t(lead) + 1) != 0)
        out.erase(std::remove_if(out.begin(), out.end(),
                                 [&](const AbilityCardEntry& e) { return !mission_view_.hooks.room.shows_ability(std::int64_t(lead) + 1, e.ability); }),
                  out.end());
    static const bool no_badge = [] { const char* e = std::getenv("OMC_NO_CHARGE_BADGE"); return e && e[0] == '1'; }();
    if (!no_badge) {
        auto ticks = [](double s) { return int(s * double(sim::World::kTicksPerSecond) + 0.5); };
        const int32_t owner = lead < world_.units().size() ? world_.units()[lead].player : -1;
        for (AbilityCardEntry& e : out) {
            const data::ChargeSpec c = data::ability_cost_charge(cast_policy_ ? cast_policy_->catalog_of(world_, owner, e.ability) : *cat_, e.ability);
            if (!c.found || c.count_max <= 1.0) continue;
            const int32_t start = int32_t(c.cast_start());
            e.charges = world_.charge_pool_count(owner, c.link.empty() ? e.ability : c.link, start, int32_t(c.count_max),
                                                 ticks(c.time_start), ticks(c.time_use));
        }
        mark_restocks(lead, out);
    }
    mark_spent(out);
    return out;
}

std::vector<AbilityCardEntry> MeleeGame::merge_selection_abilities(CommandCard& card) const {
    std::vector<AbilityCardEntry> out;
    if (!cat_) return out;
    std::vector<AbilityCardEntry> entries = selection_ability_entries();
    if (entries.empty()) return out;
    auto occupied = [&](int s) {
        if (s < 0 || s >= CommandCard::kSlots) return true;
        if (s == CommandCard::kCancelSlot)
            return card.slots[s].state != ButtonState::Empty && !card.slots[s].is_cancel;
        return card.slots[s].state != ButtonState::Empty;
    };
    std::string burrow_ab, unburrow_ab;
    if (!selection_.empty()) {
        const std::uint32_t lead = selection_.front();
        if (lead < world_.units().size() && !world_.units()[lead].catalog_id.empty()) {
            const std::string& lid = world_.units()[lead].catalog_id;
            burrow_ab = cat_->burrow_ability(lid);
            const std::string var = cat_->burrowed_variant(lid);
            unburrow_ab = var.empty() ? cat_->unburrow_ability(lid) : cat_->unburrow_ability(var);
            if (unburrow_ab.empty()) unburrow_ab = cat_->unburrow_ability(lid);
        }
    }
    std::vector<int> claimed_cells;
    for (AbilityCardEntry& e : entries) {
        if (e.card != armed_.card_page) continue;
        if (e.slot >= 0) {
            bool taken = false;
            for (int c : claimed_cells)
                if (c == e.slot) { taken = true; break; }
            if (taken) continue;
            if (!e.ability.empty()) {
                auto akey = cat_->scalar("CAbil", e.ability, "ActorKey");
                if (akey && (*akey == "BurrowDown" || *akey == "BurrowUp" || *akey == "LiftOffLand"))
                    continue;
            }
            if (e.slot >= 0 && e.slot < CommandCard::kSlots && !e.icon.empty() &&
                card.slots[e.slot].icon == e.icon)
                continue;
            claimed_cells.push_back(e.slot);
        }
        if (e.slot < 0 || occupied(e.slot)) continue;
        const int slot = e.slot;
        CommandButton btn;
        btn.icon = e.icon;
        btn.name = e.name;
        btn.hotkey = e.hotkey;
        btn.ability = 0;
        btn.cooldown = e.cooldown;
        btn.autocast = e.autocast;
        btn.charges = e.charges;
        btn.state = resolve_button_state(e.requirement_met && !e.spent, e.cooldown);
        card.slots[slot] = btn;
        out.push_back(e);
    }
    return out;
}

std::vector<AbilityCardEntry> MeleeGame::selection_card_abilities() {
    return command_card_layout().abilities;
}

bool card_hotkey_first_char_old() {
    static const bool v = std::getenv("OMC_CARD_HOTKEY_FIRST_CHAR_OLD") != nullptr;
    return v;
}

static std::string hotkey_key_name(std::string name) {
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t' || name.back() == '\r')) name.pop_back();
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') name[0] = char(name[0] - 'a' + 'A');
    if (name == "Esc") name = "Escape";
    return name;
}

bool hotkey_names_match(const std::string& spec, const std::vector<std::string>& keys) {
    std::size_t start = 0;
    while (start <= spec.size()) {
        std::size_t comma = spec.find(',', start);
        if (comma == std::string::npos) comma = spec.size();
        const std::string name = hotkey_key_name(spec.substr(start, comma - start));
        start = comma + 1;
        if (name.empty() || name.find('+') != std::string::npos) continue;
        for (const std::string& k : keys)
            if (hotkey_key_name(k) == name) return true;
    }
    return false;
}

int card_slot_for_keys(const CommandCard& card, const std::vector<std::string>& keys) {
    if (keys.empty()) return -1;
    for (int i = 0; i < CommandCard::kSlots; ++i) {
        const CommandButton& b = card.slots[i];
        if (b.state == ButtonState::Empty || b.hotkey.empty()) continue;
        if (hotkey_names_match(b.hotkey, keys)) return i;
    }
    return -1;
}

int card_slot_for_key(const CommandCard& card, char key) {
    if (!key) return -1;
    const char up = (key >= 'a' && key <= 'z') ? char(key - 'a' + 'A') : key;
    if (!card_hotkey_first_char_old()) return card_slot_for_keys(card, {std::string(1, up)});
    for (int i = 0; i < CommandCard::kSlots; ++i) {
        const CommandButton& b = card.slots[i];
        if (b.state == ButtonState::Empty || b.hotkey.empty()) continue;
        const char h = b.hotkey[0];
        const char hu = (h >= 'a' && h <= 'z') ? char(h - 'a' + 'A') : h;
        if (hu == up) return i;
    }
    return -1;
}

MeleeGame::CardLayout MeleeGame::command_card_layout() {
    CardLayout l;
    l.card = compose_command_card(l.builds, l.abilities, l.trains, l.submenus);
    return l;
}

std::vector<MeleeGame::SubmenuCardEntry> MeleeGame::merge_selection_submenus(CommandCard& card) {
    std::vector<SubmenuCardEntry> out;
    if (!cat_ || cfg_.human_player < 0) return out;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const auto cards = cat_->unit_command_cards(card_unit_id(u));
        for (const auto& c : cards) {
            if (int(c.index) != armed_.card_page) continue;
            for (const auto& sl : c.slots) {
                if (sl.type == "Passive") {
                    if (sl.row < 0 || sl.col < 0) continue;
                    const int slot = sl.row * CommandCard::kCols + sl.col;
                    if (slot < 0 || slot >= CommandCard::kSlots) continue;
                    if (!sl.requirements.empty()) {
                        const data::TechState st = human_tech_state(id);
                        if (!data::eval_requirement(*cat_, sl.requirements, "Use", st)) continue;
                    }
                    CommandButton btn;
                    if (auto ic = cat_->button_icon(sl.face)) btn.icon = std::move(*ic);
                    if (auto hk = cat_->button_hotkey(sl.face, sl.row, sl.col)) btn.hotkey = std::move(*hk);
                    if (auto nm = cat_->button_display_name(sl.face)) btn.name = std::move(*nm);
                    if (btn.name.empty()) btn.name = sl.face;
                    btn.ability = 0;
                    btn.state = ButtonState::Enabled;
                    btn.is_passive = true;
                    card.slots[slot] = btn;
                    continue;
                }
                if (sl.type == "SelectLarva") {
                    if (sl.row < 0 || sl.col < 0) continue;
                    const int slot = sl.row * CommandCard::kCols + sl.col;
                    if (slot < 0 || slot >= CommandCard::kSlots) continue;
                    bool any = false;
                    for (const sim::Unit& l : world_.units())
                        if (l.alive && l.spawn_parent == id) { any = true; break; }
                    if (!any) continue;
                    CommandButton btn;
                    if (auto ic = cat_->button_icon(sl.face)) btn.icon = std::move(*ic);
                    if (auto hk = cat_->button_hotkey(sl.face, sl.row, sl.col)) btn.hotkey = std::move(*hk);
                    if (auto nm = cat_->button_display_name(sl.face)) btn.name = std::move(*nm);
                    if (btn.name.empty()) btn.name = sl.face;
                    btn.ability = 0;
                    btn.state = ButtonState::Enabled;
                    btn.select_larva = id;
                    card.slots[slot] = btn;
                    continue;
                }
                if (sl.type == "SelectBuilder") {
                    if (sl.row < 0 || sl.col < 0) continue;
                    const int slot = sl.row * CommandCard::kCols + sl.col;
                    if (slot < 0 || slot >= CommandCard::kSlots) continue;
                    std::uint32_t builder = sim::kNoTarget;
                    for (const sim::Unit& w : world_.units())
                        if (w.alive && w.construct_target == id) {
                            builder = w.id;
                            break;
                        }
                    if (builder == sim::kNoTarget) continue;
                    CommandButton btn;
                    if (auto ic = cat_->button_icon(sl.face)) btn.icon = std::move(*ic);
                    if (auto hk = cat_->button_hotkey(sl.face, sl.row, sl.col)) btn.hotkey = std::move(*hk);
                    if (auto nm = cat_->button_display_name(sl.face)) btn.name = std::move(*nm);
                    if (btn.name.empty()) btn.name = sl.face;
                    btn.ability = 0;
                    btn.state = ButtonState::Enabled;
                    btn.select_builder = builder;
                    card.slots[slot] = btn;
                    continue;
                }
                if (sl.type != "Submenu" && sl.type != "CancelSubmenu") continue;
                if (sl.row < 0 || sl.col < 0) continue;
                SubmenuCardEntry e;
                e.slot = sl.row * CommandCard::kCols + sl.col;
                e.target_page =
                    sl.type == "CancelSubmenu" ? 0 : card_page_of_submenu(sl.submenu_id);
                if (auto nm = cat_->button_display_name(sl.face)) e.name = std::move(*nm);
                if (e.name.empty()) e.name = sl.face;
                if (auto ic = cat_->button_icon(sl.face)) e.icon = std::move(*ic);
                if (auto hk = cat_->button_hotkey(sl.face, sl.row, sl.col)) e.hotkey = std::move(*hk);
                if (e.slot < 0 || e.slot >= CommandCard::kSlots) continue;
                CommandButton btn;
                btn.icon = e.icon;
                btn.name = e.name;
                btn.hotkey = e.hotkey;
                btn.ability = 0;
                btn.state = ButtonState::Enabled;
                card.slots[e.slot] = btn;
                out.push_back(std::move(e));
            }
            break;
        }
        break;
    }
    return out;
}

CommandCard MeleeGame::compose_command_card_cached(std::vector<BuildCardEntry>& builds, std::vector<AbilityCardEntry>& abils,
                                                   std::vector<TrainCardEntry>& trains, std::vector<SubmenuCardEntry>& submenus) {
    if (!card_cache_on_) return compose_command_card(builds, abils, trains, submenus);
    const std::uint64_t h = world_.state_hash() ^ (std::uint64_t(int(outcome_)) * 0x9E3779B97F4A7C15ull);
    CardCache& c = card_cache_;
    if (c.valid && c.hash == h && c.selection == selection_ && c.page == armed_.card_page &&
        c.producer == order_rules_.producer &&
        c.units == world_.units().size() && c.active == armed_.groups.active &&
            c.groups == armed_.groups.subgroups.size()) {
        render::frame_prof_count("card.reused", 1.0);
        ++card_cache_hits_;
        builds = c.builds;
        abils = c.abils;
        trains = c.trains;
        submenus = c.submenus;
        return c.card;
    }
    c.valid = false;
    c.hash = h;
    c.selection = selection_;
    c.page = armed_.card_page;
    c.producer = order_rules_.producer;
    c.units = world_.units().size();
    c.active = armed_.groups.active;
    c.groups = armed_.groups.subgroups.size();
    c.card = compose_command_card(builds, abils, trains, submenus);
    c.builds = builds;
    c.abils = abils;
    c.trains = trains;
    c.submenus = submenus;
    c.valid = true;
    return c.card;
}

template <class Live, class... Rows>
static void only_live(CommandCard& card, const Live& is_live, Rows&... rows) {
    for (int i = 0; i < CommandCard::kSlots; ++i)
        if (card.slots[i].state != ButtonState::Empty && !card.slots[i].is_cancel && !is_live(i)) card.slots[i].state = ButtonState::Disabled;
    (rows.clear(), ...);
}

CommandCard MeleeGame::compose_command_card(std::vector<BuildCardEntry>& builds,
                                            std::vector<AbilityCardEntry>& abils,
                                            std::vector<TrainCardEntry>& trains,
                                            std::vector<SubmenuCardEntry>& submenus) {
    const PlayerView view(ctx_, cfg_.human_player);
    static const bool kActiveSubgroupOld = std::getenv("OMC_CARD_ACTIVE_SUBGROUP_OLD") != nullptr;
    if (!kActiveSubgroupOld && armed_.groups.subgroups.size() > 1) {
        const std::size_t a = armed_.groups.active < armed_.groups.subgroups.size() ? armed_.groups.active : 0;
        std::vector<std::uint32_t> members;
        for (std::uint32_t id : armed_.groups.subgroups[a].units)
            if (std::find(selection_.begin(), selection_.end(), id) != selection_.end()) members.push_back(id);
        if (!members.empty() && members.size() != selection_.size()) {
            selection_.swap(members);
            card_full_selection_ = &members;
            const CommandCard active_card = compose_subgroup_card(builds, abils, trains, submenus);
            card_full_selection_ = nullptr;
            selection_.swap(members);
            return active_card;
        }
    }
    return compose_subgroup_card(builds, abils, trains, submenus);
}

void MeleeGame::grey_abilities_off(CommandCard& card, const std::vector<AbilityCardEntry>& abils) const {
    std::uint32_t all = ~0u;
    bool own = false;
    for (const std::uint32_t id : selection_) {
        if (id >= world_.units().size() || !world_.units()[id].alive || world_.units()[id].player != cfg_.human_player) continue;
        own = true;
        all &= world_.units()[id].orders_off;
    }
    if (!own) return;
    const auto off = [&](sim::OrderType t) { return ((all >> unsigned(t)) & 1u) != 0; };
    for (CommandButton& b : card.slots) {
        if (b.state == ButtonState::Empty || b.is_cancel) continue;
        if ((b.ability == kMeleeAbilMove && off(sim::OrderType::Move)) || (b.ability == kMeleeAbilPatrol && off(sim::OrderType::Patrol)) ||
            (b.ability == kMeleeAbilHold && off(sim::OrderType::HoldPosition)) || (b.ability == kMeleeAbilStop && off(sim::OrderType::Idle)) ||
            (b.ability == kMeleeAbilAttack && off(sim::OrderType::AttackMove)))
            b.state = ButtonState::Disabled;
    }
    const std::uint32_t lead = human_lead_caster();
    if (!cat_ || lead >= world_.units().size() || world_.units()[lead].abils_off.empty()) return;
    for (const data::Catalog::AbilityCardButton& b : cat_->unit_ability_card_buttons(card_unit_id(world_.units()[lead]))) {
        const int slot = b.row * CommandCard::kCols + b.col;
        if (b.card != armed_.card_page || b.command == "Cancel" || b.row < 0 || b.col < 0 || slot >= CommandCard::kSlots) continue;
        CommandButton& cell = card.slots[slot];
        if (cell.state == ButtonState::Empty || cell.is_cancel || !ability_off(lead, b.ability)) continue;
        const bool other = std::any_of(abils.begin(), abils.end(), [&](const AbilityCardEntry& e) { return e.slot == slot && e.ability != b.ability; });
        if (!other) cell.state = ButtonState::Disabled;
    }
}

static void hide_abilities(const data::Catalog& cat, const campaign::RoomState& room, std::uint32_t lead, const std::string& unit_id, int page,
                           CommandCard& card, std::vector<MeleeGame::BuildCardEntry>& builds, const std::vector<AbilityCardEntry>& abils,
                           std::vector<MeleeGame::TrainCardEntry>& trains) {
    for (const data::Catalog::AbilityCardButton& b : cat.unit_ability_card_buttons(unit_id)) {
        const int slot = b.row * CommandCard::kCols + b.col;
        if (b.card != page || b.row < 0 || b.col < 0 || slot >= CommandCard::kSlots) continue;
        if (room.shows_ability(std::int64_t(lead) + 1, b.ability) || card.slots[slot].is_cancel) continue;
        const auto here = [slot](const auto& e) { return e.slot == slot; };
        if (std::any_of(abils.begin(), abils.end(), here)) continue;
        card.slots[slot] = CommandButton{};
        builds.erase(std::remove_if(builds.begin(), builds.end(), here), builds.end());
        trains.erase(std::remove_if(trains.begin(), trains.end(), here), trains.end());
    }
}

CommandCard MeleeGame::compose_subgroup_card(std::vector<BuildCardEntry>& builds,
                                             std::vector<AbilityCardEntry>& abils,
                                             std::vector<TrainCardEntry>& trains,
                                             std::vector<SubmenuCardEntry>& submenus) {
    if (armed_.card_page != 0 && !lead_authors_card_page(armed_.card_page)) armed_.card_page = 0;
    CommandCard card =
        armed_.card_page == 0 ? build_melee_command_card(command_context()) : CommandCard{};
    submenus = merge_selection_submenus(card);
    builds = merge_selection_build(card);
    abils = merge_selection_abilities(card);
    trains = merge_selection_train(card);
    if (const std::uint32_t lead = human_lead_caster(); lead < world_.units().size() && world_.units()[lead].land_early) {
        for (BuildCardEntry& e : builds) e.requirement_met = false;
        for (TrainCardEntry& e : trains) e.requirement_met = false;
        for (AbilityCardEntry& e : abils)
            if (e.command != "Cancel") e.requirement_met = false;
        for (int i = 0; i < CommandCard::kSlots; ++i)
            if (card.slots[i].state == ButtonState::Enabled && !card.slots[i].is_cancel) card.slots[i].state = ButtonState::Disabled;
    }
    int authored_cancel = -1;
    for (int i = 0; i < CommandCard::kSlots; ++i) {
        if (card.slots[i].is_cancel || card.slots[i].state == ButtonState::Empty) continue;
        std::string ic = card.slots[i].icon;
        for (char& ch : ic) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (ic.find("btn-command-cancel") != std::string::npos) { authored_cancel = i; break; }
    }
    if (authored_cancel >= 0) {
        card.slots[authored_cancel].is_cancel = true;
        if (authored_cancel != CommandCard::kCancelSlot &&
            card.slots[CommandCard::kCancelSlot].is_cancel)
            card.slots[CommandCard::kCancelSlot] = CommandButton{};
    }

    if (selected_constructing_building() != sim::kNoTarget ||
        selected_training_producer() != sim::kNoTarget || !selected_cancel_eggs().empty()) {
        if (authored_cancel >= 0) card.slots[authored_cancel].is_cancel = true;
        else {
            card.set_cancel(command_context().cancel_icon);
            static const bool kLiteralOld = std::getenv("OMC_CARD_LITERAL_NAMES_OLD") != nullptr;
            if (cat_ && !kLiteralOld)
                if (auto n = cat_->button_display_name("Cancel"); n && !n->empty()) card.slots[CommandCard::kCancelSlot].name = *n;
        }
    } else if (armed_.card_page == 0 && !OMC_ENV_ONCE("OMC_IDLE_CANCEL_CELL")) {
        bool morphing = false;
        for (std::uint32_t id : selection_)
            if ((id < world_.units().size() && world_.is_morphing(id)) || order_rules_.kept.root_walks.count(id)) morphing = true;
        static const bool kNoChannelCancel = std::getenv("OMC_NO_CHANNEL_CANCEL") != nullptr;
        if (!kNoChannelCancel)
            for (std::uint32_t id : selection_)
                if (id < world_.units().size() && world_.is_channelling(id)) morphing = true;
        if (!morphing)
            for (int i = 0; i < CommandCard::kSlots; ++i)
                if (card.slots[i].is_cancel) card.slots[i] = CommandButton{};
    }
    std::vector<int> grey_slots;
    if (cat_ && !OMC_ENV_ONCE("OMC_DISABLED_CARD_OLD") && !selection_.empty() && selection_[0] < world_.units().size()) {
        const std::uint32_t lead = selection_[0];
        const sim::Unit& lu = world_.unit(lead);
        bool keep_cancel = false, clear = false, grey_only = false;
        if (lu.alive && lu.player == cfg_.human_player) {
            static const bool kDisabledCardOld = std::getenv("OMC_DISABLED_BEHAVIOR_CARD_OLD") != nullptr;
            static const bool kGreyOld = std::getenv("OMC_DISABLED_BEHAVIOR_GREY_OLD") != nullptr;
            if (lu.salvage_timer.raw() > 0) {
                if (kGreyOld) clear = true;
                else grey_only = true;
            } else if (!kDisabledCardOld && world_.abils_disabled(lu)) {
                if (kGreyOld) clear = true;
                else grey_only = true;
            }
            const auto it = order_rules_.kept.morph_abil.find(lead);
            if (world_.is_morphing(lead) && it != order_rules_.kept.morph_abil.end())
                for (const core::XmlNode& n : cat_->resolved("CAbil", it->second))
                    if (n.name == "Flags" && n.attr_or("index", "") == "DisableAbils" && n.attr_or("value", "0") != "0")
                        clear = keep_cancel = true;
        }
        static const bool kCancelOnly = std::getenv("OMC_MORPH_CARD_CANCEL_ONLY") != nullptr;
        if (clear && keep_cancel && !kCancelOnly && lu.salvage_timer.raw() <= 0) {
            static const bool kMorphBehaviorOnOld = std::getenv("OMC_MORPH_BEHAVIOR_ON_CARD_OLD") != nullptr;
            std::vector<std::string> link_off;
            if (const auto mit = order_rules_.kept.morph_abil.find(lead); !kMorphBehaviorOnOld && mit != order_rules_.kept.morph_abil.end())
                for (const core::XmlNode& n : cat_->resolved("CAbil", mit->second)) {
                    if (n.name != "BehaviorOn") continue;
                    const std::string beh = n.attr_or("value", "");
                    if (beh.empty()) continue;
                    if (const auto bb = cat_->behavior_buff(beh))
                        link_off.insert(link_off.end(), bb->disabled_abils.begin(), bb->disabled_abils.end());
                }
            std::vector<int> live;
            for (const AbilityCardEntry& e : abils)
                if (const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability); ce && ce->tag == "CAbilRally" &&
                    std::find(link_off.begin(), link_off.end(), e.ability) == link_off.end())
                    live.push_back(e.slot);
            auto is_live = [&](int s) { return std::find(live.begin(), live.end(), s) != live.end(); };
            only_live(card, is_live, builds, trains, submenus);
            abils.erase(std::remove_if(abils.begin(), abils.end(), [&](const AbilityCardEntry& e) { return !is_live(e.slot); }),
                        abils.end());
            clear = false;
        }
        if (grey_only && !clear) {
            std::vector<int> live;
            for (const AbilityCardEntry& e : abils)
                if (const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
                    ce && (ce->tag == "CAbilMove" || ce->tag == "CAbilStop" || ce->tag == "CAbilAttack"))
                    live.push_back(e.slot);
            for (int i = 0; i < CommandCard::kSlots; ++i) {
                const std::uint32_t a = card.slots[i].ability;
                if (a == kMeleeAbilMove || a == kMeleeAbilStop || a == kMeleeAbilHold || a == kMeleeAbilAttack || a == kMeleeAbilPatrol)
                    live.push_back(i);
            }
            auto is_live = [&](int s) { return std::find(live.begin(), live.end(), s) != live.end(); };
            only_live(card, is_live, builds, trains, submenus);
            for (const AbilityCardEntry& e : abils)
                if (!is_live(e.slot)) grey_slots.push_back(e.slot);
        }
        if (clear) {
            for (int i = 0; i < CommandCard::kSlots; ++i)
                if (!(keep_cancel && card.slots[i].is_cancel)) card.slots[i] = CommandButton{};
            auto gone = [&](int s) { return s < 0 || s >= CommandCard::kSlots || card.slots[s].state == ButtonState::Empty; };
            builds.erase(std::remove_if(builds.begin(), builds.end(), [&](const BuildCardEntry& e) { return gone(e.slot); }), builds.end());
            abils.erase(std::remove_if(abils.begin(), abils.end(), [&](const AbilityCardEntry& e) { return gone(e.slot); }), abils.end());
            trains.erase(std::remove_if(trains.begin(), trains.end(), [&](const TrainCardEntry& e) { return gone(e.slot); }), trains.end());
            submenus.erase(std::remove_if(submenus.begin(), submenus.end(), [&](const SubmenuCardEntry& e) { return gone(e.slot); }),
                           submenus.end());
        }
    }
    if (cat_ && !selection_.empty() && selection_[0] < world_.units().size()) {
        static const bool kHaltOld = std::getenv("OMC_HALT_IDLE_OLD") != nullptr;
        static const bool kRallyOld = std::getenv("OMC_RALLY_MOBILE_OLD") != nullptr;
        static const bool kToggleOld = std::getenv("OMC_TOGGLE_PAIR_OLD") != nullptr;
        static const bool kRedirectOld = std::getenv("OMC_REDIRECT_EMPTY_OLD") != nullptr;
        static const bool kEffectCancelOld = std::getenv("OMC_EFFECT_CANCEL_IDLE_OLD") != nullptr;
        static const bool kAbilArrayOld = std::getenv("OMC_CARD_ABILARRAY_OLD") != nullptr;
        const std::uint32_t lead_id = selection_[0];
        const sim::Unit& lu = world_.unit(lead_id);
        const bool building = lu.constructing || lu.warp_forming;
        const bool mobile = lu.speed.raw() != 0 || lu.flying;
        std::vector<std::string> carried;
        if (!kAbilArrayOld) carried = cat_->array_links("CUnit", card_unit_id(lu), "AbilArray");
        std::vector<int> drop;
        for (const AbilityCardEntry& e : abils) {
            if (e.slot < 0 || e.slot >= CommandCard::kSlots || card.slots[e.slot].is_cancel) continue;
            const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
            if (!ce) continue;
            if (!kAbilArrayOld && !carried.empty() && ce->tag == "CAbilRally" &&
                std::find(carried.begin(), carried.end(), e.ability) == carried.end())
                drop.push_back(e.slot);
            if (!kRedirectOld && (ce->tag == "CAbilRedirectInstant" || ce->tag == "CAbilRedirectTarget") &&
                world_.cargo_used(lead_id) <= 0)
                drop.push_back(e.slot);
            if (!kEffectCancelOld && e.command == "Cancel" && ce->tag.rfind("CAbilEffect", 0) == 0 &&
                !effect_cancel_live(lead_id))
                drop.push_back(e.slot);
            if (!kHaltOld && (ce->tag == "CAbilBuildable" || ce->tag == "CAbilBuildInProgress") && !building)
                drop.push_back(e.slot);
            if (!kRallyOld && ce->tag == "CAbilRally" && mobile && !building) drop.push_back(e.slot);
            if (!kToggleOld && ce->tag == "CAbilMorph") {
                const auto ms = cat_->morph_spec(e.ability);
                if (ms && !ms->target.empty() && ms->target == card_unit_id(lu)) drop.push_back(e.slot);
            }
            if (!kToggleOld && ce->tag == "CAbilTransport" && e.command.rfind("Unload", 0) == 0 &&
                world_.cargo_used(selection_[0]) <= 0)
                drop.push_back(e.slot);
            if (!kToggleOld && ce->tag == "CAbilBehavior" && (e.command == "On" || e.command == "Off")) {
                bool active = false;
                for (const std::string& beh : cat_->array_links("CAbil", e.ability, "BehaviorArray")) {
                    const std::uint32_t h = behavior_id_hash(beh);
                    for (const sim::BehaviorInstance& bi : lu.behaviors)
                        if (!bi.innate && (bi.src == h || bi.present_src == h)) active = true;
                    if (!cat_->behavior_weapon_enable(beh).empty() && lu.toggle_wpn_on) active = true;
                }
                if (runs_by_itself(*cat_, lu, card_unit_id(lu), e.ability)) active = true;
                if ((e.command == "Off") != active) drop.push_back(e.slot);
            }
        }
        for (int s : drop) card.slots[s] = CommandButton{};
        if (!drop.empty() || !grey_slots.empty())
            abils.erase(std::remove_if(abils.begin(), abils.end(),
                                       [&](const AbilityCardEntry& e) {
                                           return std::find(drop.begin(), drop.end(), e.slot) != drop.end() ||
                                                  std::find(grey_slots.begin(), grey_slots.end(), e.slot) != grey_slots.end();
                                       }),
                        abils.end());
        static const bool kBuilderHaltOld = std::getenv("OMC_BUILDER_HALT_OLD") != nullptr;
        if (!kBuilderHaltOld && armed_.card_page == 0 && lu.alive && lu.player == cfg_.human_player &&
            world_.is_building_now(lead_id)) {
            for (const data::Catalog::AbilityCardButton& b : cat_->unit_ability_card_buttons(card_unit_id(lu))) {
                if (b.command != "Halt" || b.card != 0 || b.row < 0 || b.col < 0) continue;
                const data::Catalog::Entry* ce = cat_->find("CAbil", b.ability);
                if (!ce || ce->tag != "CAbilBuild") continue;
                AbilityCardEntry e;
                e.ability = b.ability;
                e.command = b.command;
                e.face = e.name = b.face;
                if (auto nm = cat_->button_display_name(b.face)) e.name = std::move(*nm);
                if (auto ic = cat_->button_icon(b.face)) e.icon = std::move(*ic);
                if (auto hk = cat_->button_hotkey(b.face, b.row, b.col)) e.hotkey = std::move(*hk);
                e.slot = b.row * 5 + b.col;
                if (e.slot >= CommandCard::kSlots) continue;
                CommandButton btn;
                btn.icon = e.icon;
                btn.name = e.name;
                btn.hotkey = e.hotkey;
                btn.state = ButtonState::Enabled;
                card.slots[e.slot] = btn;
                abils.erase(std::remove_if(abils.begin(), abils.end(),
                                           [&](const AbilityCardEntry& o) { return o.slot == e.slot; }),
                            abils.end());
                builds.erase(std::remove_if(builds.begin(), builds.end(),
                                            [&](const BuildCardEntry& o) { return o.slot == e.slot; }),
                             builds.end());
                abils.push_back(e);
                break;
            }
        }
    }
    grey_abilities_off(card, abils);
    const std::uint32_t lead_id = human_lead_caster();
    if (cat_ && lead_id < world_.units().size() && mission_view_.hooks.room.hidden_abilities.count(std::int64_t(lead_id) + 1) != 0)
        hide_abilities(*cat_, mission_view_.hooks.room, lead_id, card_unit_id(world_.units()[lead_id]), armed_.card_page, card, builds, abils, trains);
    return card;
}

bool MeleeGame::lead_authors_card_page(int page) const {
    if (!cat_) return false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        for (const auto& c : cat_->unit_command_cards(card_unit_id(u)))
            if (int(c.index) == page) return true;
        return false;
    }
    return false;
}

int MeleeGame::card_page_of_submenu(const std::string& card_id) const {
    if (!cat_ || card_id.empty()) return 0;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        const auto cards = cat_->unit_command_cards(card_unit_id(u));
        for (std::size_t i = 0; i < cards.size(); ++i)
            if (cards[i].card_id == card_id) return int(cards[i].index);
        break;
    }
    return 0;
}

bool MeleeGame::refuse_cost(int minerals, int gas) {
    if (card_refusal_old() || cfg_.human_player < 0) return false;
    const sim::Player& hp = world_.player(cfg_.human_player);
    if (hp.minerals < minerals) {
        world_.report_error(cfg_.human_player, sim::CmdError::NotEnoughMinerals);
        return true;
    }
    if (hp.gas < gas) {
        world_.report_error(cfg_.human_player, sim::CmdError::NotEnoughVespene);
        return true;
    }
    return false;
}

bool MeleeGame::refuse_ability_press(const AbilityCardEntry& e, float cell_cooldown) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (card_refusal_old() || !cat_ || cfg_.human_player < 0 || e.command == "Cancel") return false;
    const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
    if (!ce) return false;
    if (ce->tag == "CAbilResearch") {
        const data::Catalog::ResearchInfo ri = cat_->research_slot_info(e.ability, e.command);
        return ri.found && refuse_cost(ri.minerals, ri.gas);
    }
    if (ce->tag == "CAbilMorph" || ce->tag == "CAbilMorphPlacement") {
        const data::Catalog::MorphAbilityCost mc = cat_->morph_ability_cost(e.ability);
        return mc.found && refuse_cost(mc.minerals, mc.gas);
    }
    static const bool kReasonOld = std::getenv("OMC_CAST_REFUSAL_OLD") != nullptr;
    if (!kReasonOld) cell_cooldown = std::max(cell_cooldown, script_orders_.cooldown_shown(ctx_, selection_, e.ability, e.command));
    static const bool kCoolingOld = std::getenv("OMC_CAST_COOLING_PRESS_OLD") != nullptr;
    if (!kCoolingOld) cell_cooldown = std::max(cell_cooldown, card_cooldown_shown(e.ability));
    if (cell_cooldown > 0.0f || e.spent) {
        static const bool kChargeOld = std::getenv("OMC_CHARGE_REFUSAL_OLD") != nullptr;
        world_.report_error(cfg_.human_player, e.spent && !kChargeOld ? sim::CmdError::NotEnoughCharges : sim::CmdError::Cooldown);
        return true;
    }
    const sim::Fixed cost = order_rules_.player_energy_cost(ctx_, cfg_.human_player, e.ability);
    if (cost.raw() <= 0) return false;
    bool carrier = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player || u.energy_max.raw() <= 0) continue;
        if (!cat_->unit_carries_ability(u.catalog_id, e.ability)) continue;
        carrier = true;
        if (u.energy >= sim::behavior_scaled(u, &sim::BehaviorExtras::energy_cost, cost)) return false;
    }
    if (!carrier) return false;
    world_.report_error(cfg_.human_player, sim::CmdError::NotEnoughEnergy);
    return true;
}

std::vector<MeleeGame::TrainCardEntry> MeleeGame::selection_train_entries() const {
    std::vector<TrainCardEntry> out;
    if (!cat_ || cfg_.human_player < 0) return out;
    std::uint32_t producer = sim::kNoTarget;
    std::vector<data::Catalog::TrainProduct> products;
    std::vector<data::Catalog::TrainProduct> warp_products;
    bool queue_closed = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing || u.catalog_id.empty()) continue;
        if (morph_blocks_queue(id)) {
            if (OMC_ENV_ONCE("OMC_MORPH_CARD_CANCEL_ONLY")) break;
            queue_closed = true;
        }
        std::vector<data::Catalog::TrainProduct> ps = cat_->unit_train_products(card_unit_id(u));
        const std::vector<data::Catalog::TrainProduct> ws = cat_->unit_warp_products(u.catalog_id);
        if (!ps.empty() || !ws.empty()) {
            producer = id;
            products = std::move(ps);
            warp_products = ws;
            break;
        }
    }
    if (producer == sim::kNoTarget) return out;
    const data::TechState st = human_tech_state(producer);
    const sim::Player& hp = world_.player(cfg_.human_player);
    for (const data::Catalog::TrainProduct& tp : products) {
        if (data::requirement_hidden(*cat_, tp.requirement, st) || !rules::command_allowed(world_, cfg_.human_player, tp.ability, tp.command)) continue;
        static const bool kUnpoweredHideOld = std::getenv("OMC_UNPOWERED_HIDE_OLD") != nullptr;
        const bool unpowered = unpowered_offer_blocked(producer, tp.ability);
        if (unpowered && kUnpoweredHideOld) continue;
        TrainCardEntry e;
        e.producer = producer;
        e.unit = tp.unit;
        e.name = "Train " + tp.unit;
        if (auto nm = cat_->button_display_name(tp.face)) e.name = std::move(*nm);
        if (auto ic = cat_->button_icon(tp.face)) e.icon = std::move(*ic);
        if (auto hk = cat_->button_hotkey(tp.face, tp.row, tp.col)) e.hotkey = std::move(*hk);
        if (tp.row >= 0 && tp.col >= 0) e.slot = tp.row * 5 + tp.col;
        e.card = tp.card;
        data::UnitCost c = data::unit_cost(*cat_, tp.unit);
        if (!OMC_ENV_ONCE("OMC_TRAIN_PAIR_SINGLE"))
            if (const auto row = cat_->ability_info_row(tp.ability, tp.command); row && row->unit_count > 1) {
                c.minerals *= row->unit_count;
                c.gas *= row->unit_count;
                e.count = row->unit_count;
            }
        const sim::TrainRow row = world_.train_row(producer, tp.unit);
        c.minerals = std::max(0, c.minerals + row.minerals);
        c.gas = std::max(0, c.gas + row.gas);
        e.minerals = c.minerals;
        e.gas = c.gas;
        e.charges = world_.train_row_charges(cfg_.human_player, row);
        e.cooldown = float(world_.train_row_cooldown(cfg_.human_player, row).to_double());
        const double t = folded_train_time(tp.ability, tp.command, tp.time);
        e.time = t > 0 ? sim::Fixed::from_double(t) : sim::Fixed();
        const bool affordable = hp.minerals >= c.minerals && hp.gas >= c.gas;
        const bool req_ok = order_rules_.production.can_produce(*cat_, tp.ability, tp.unit, st) && card_unit_allowed(tp.unit);
        e.tech_met = req_ok;
        e.requirement_met = (affordable || !card_refusal_old()) && e.tech_met && !queue_closed && !unpowered;
        if (!e.requirement_met)
            if (const std::uint32_t taker = group_train_taker(producer, tp.ability, tp.unit); taker != sim::kNoTarget) {
                e.producer = taker;
                e.tech_met = true;
                e.requirement_met = affordable || !card_refusal_old();
            }
        if (e.charges >= 0 && e.charges < row.charge_use) e.requirement_met = false;
        out.push_back(std::move(e));
    }
    for (const data::Catalog::TrainProduct& wp : warp_products) {
        if (data::requirement_hidden(*cat_, wp.requirement, st)) continue;
        static const bool kUnpoweredWarpHideOld = std::getenv("OMC_UNPOWERED_HIDE_OLD") != nullptr;
        const bool unpowered = unpowered_offer_blocked(producer, wp.ability);
        if (unpowered && kUnpoweredWarpHideOld) continue;
        TrainCardEntry e;
        e.producer = producer;
        e.unit = wp.unit;
        e.warp = true;
        e.warp_charge = wp.warp_charge;
        e.name = "Warp in " + wp.unit;
        if (auto nm = cat_->button_display_name(wp.face)) e.name = std::move(*nm);
        if (auto ic = cat_->button_icon(wp.face)) e.icon = std::move(*ic);
        if (auto hk = cat_->button_hotkey(wp.face, wp.row, wp.col)) e.hotkey = std::move(*hk);
        if (wp.row >= 0 && wp.col >= 0) e.slot = wp.row * 5 + wp.col;
        e.card = wp.card;
        const data::UnitCost c = data::unit_cost(*cat_, wp.unit);
        e.minerals = c.minerals;
        e.gas = c.gas;
        e.time = wp.time > 0 ? sim::Fixed::from_double(wp.time) : sim::Fixed();
        const bool affordable = hp.minerals >= c.minerals && hp.gas >= c.gas;
        const bool req_ok = order_rules_.production.can_produce(*cat_, wp.ability, wp.unit, st) && card_unit_allowed(wp.unit);
        e.tech_met = req_ok;
        const bool ready = world_.warp_ready(producer);
        e.requirement_met = (affordable || !card_refusal_old()) && req_ok && ready && !unpowered;
        if (!e.requirement_met)
            if (const std::uint32_t taker = group_warp_taker(producer, wp.ability, wp.unit); taker != sim::kNoTarget) {
                e.producer = taker;
                e.tech_met = true;
                e.requirement_met = affordable || !card_refusal_old();
            }
        out.push_back(std::move(e));
    }
    return out;
}

static bool cell_taken(const CommandCard& card, int s) {
    static const bool kPassiveOverOld = std::getenv("OMC_CARD_PASSIVE_OVER_OLD") != nullptr;
    if (s < 0 || s >= CommandCard::kSlots) return true;
    const CommandButton& b = card.slots[s];
    if (b.state == ButtonState::Empty || (s == CommandCard::kCancelSlot && b.is_cancel)) return false;
    return kPassiveOverOld || !b.is_passive;
}

std::vector<MeleeGame::TrainCardEntry> MeleeGame::merge_selection_train(CommandCard& card) const {
    std::vector<TrainCardEntry> out;
    std::vector<TrainCardEntry> entries = selection_train_entries();
    if (entries.empty()) return out;
    for (TrainCardEntry& e : entries) {
        if (e.card != armed_.card_page) continue;
        int slot = e.slot;
        if (slot < 0 || cell_taken(card, slot)) continue;
        e.slot = slot;
        CommandButton btn;
        btn.icon = e.icon;
        btn.name = e.name;
        btn.hotkey = e.hotkey;
        btn.ability = 0;
        btn.cooldown = e.cooldown;
        btn.charges = e.charges;
        btn.state = resolve_button_state(e.requirement_met, e.cooldown);
        card.slots[slot] = btn;
        out.push_back(e);
    }
    return out;
}

std::vector<MeleeGame::TrainCardEntry> MeleeGame::selection_train_card() {
    return command_card_layout().trains;
}

std::vector<MeleeGame::BuildCardEntry> MeleeGame::selection_build_entries() const {
    const PlayerView view(ctx_, cfg_.human_player);
    std::vector<BuildCardEntry> out;
    if (!cat_ || cfg_.human_player < 0) return out;
    std::uint32_t worker = sim::kNoTarget;
    std::vector<data::Catalog::BuildProduct> products;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing || u.catalog_id.empty())
            continue;
        std::vector<data::Catalog::BuildProduct> ps;
        for (data::Catalog::BuildProduct& bp : cat_->unit_build_products(card_unit_id(u))) {
            const bool summon = cat_->build_spec(bp.ability).has_value();
            if (u.is_worker || bp.instant_placement || !summon) ps.push_back(std::move(bp));
        }
        if (!ps.empty()) { worker = id; products = std::move(ps); break; }
    }
    if (worker == sim::kNoTarget) return out;
    const data::TechState st = human_tech_state(worker);
    const sim::Player& hp = world_.player(cfg_.human_player);
    static const bool kAddonCardOld = std::getenv("OMC_ADDON_CARD_OLD") != nullptr;
    const sim::Unit& host = world_.units()[worker];
    const bool addon_taken = !kAddonCardOld && (host.addon != sim::World::kAddonNone || host.addon_building != sim::World::kAddonNone);
    for (const data::Catalog::BuildProduct& bp : products) {
        if (addon_taken && bp.instant_placement && OrderRules::addon_kind_of(*cat_, bp.unit) != sim::World::kAddonNone) continue;
        if (data::requirement_hidden(*cat_, bp.requirement, st) || !rules::command_allowed(world_, cfg_.human_player, bp.ability, bp.command)) continue;
        const bool off = ability_off(worker, bp.ability);
        if (!off && unpowered_offer_blocked(worker, bp.ability)) continue;
        BuildCardEntry e;
        e.worker = worker;
        e.card = bp.card;
        e.unit = bp.unit;
        e.name = "Build " + bp.unit;
        if (auto nm = cat_->button_display_name(bp.face)) e.name = std::move(*nm);
        if (auto ic = cat_->button_icon(bp.face)) e.icon = std::move(*ic);
        if (auto hk = cat_->button_hotkey(bp.face, bp.row, bp.col)) e.hotkey = std::move(*hk);
        if (bp.row >= 0 && bp.col >= 0) e.slot = bp.row * 5 + bp.col;
        const data::UnitCost c = data::build_charge(*cat_, bp.unit, world_.units()[worker].catalog_id, bp.ability);
        e.minerals = c.minerals;
        e.gas = c.gas;
        e.time = bp.time > 0 ? sim::Fixed::from_double(bp.time) : sim::Fixed();
        e.is_gas = bp.is_gas;
        const bool affordable = hp.minerals >= c.minerals && hp.gas >= c.gas;
        const bool req_ok = order_rules_.production.can_produce(*cat_, bp.ability, bp.unit, st) && card_unit_allowed(bp.unit);
        e.tech_met = req_ok;
        e.requirement_met = (affordable || !card_refusal_old()) && req_ok;
        if (world_.units()[worker].build_charges >= 0 && !world_.build_charge_ready(worker)) e.requirement_met = false;
        if (off) e.tech_met = e.requirement_met = false;
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<MeleeGame::BuildCardEntry> MeleeGame::merge_selection_build(CommandCard& card) const {
    std::vector<BuildCardEntry> out;
    std::vector<BuildCardEntry> entries = selection_build_entries();
    if (entries.empty()) return out;
    for (BuildCardEntry& e : entries) {
        if (e.card != armed_.card_page) continue;
        int slot = e.slot;
        if (slot < 0 || cell_taken(card, slot)) continue;
        e.slot = slot;
        CommandButton btn;
        btn.icon = e.icon;
        btn.name = e.name;
        btn.hotkey = e.hotkey;
        btn.ability = 0;
        btn.state = resolve_button_state(e.requirement_met, 0.0f);
        card.slots[slot] = btn;
        out.push_back(e);
    }
    return out;
}

std::vector<MeleeGame::BuildCardEntry> MeleeGame::selection_build_card() {
    return command_card_layout().builds;
}

}

#include "match_internal.hpp"

#include "omc/app/player_options.hpp"

namespace omc::app {

std::optional<TooltipInfo> MeleeGame::hovered_card_tooltip(std::uint32_t view_w, std::uint32_t view_h,
                                                           float mx, float my,
                                                           const ConsolePanel* console) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (cfg_.human_player < 0 || !view_w || !view_h || !mission_view_.presentation.hud_drawn() || mission_view_.presentation.hides(UiFrame::CommandCard)) return std::nullopt;
    static const bool kComposeAlways = std::getenv("OMC_CARD_TOOLTIP_COMPOSE_ALWAYS") != nullptr;
    if (!kComposeAlways) {
        bool over_cell = false;
        for (int i = 0; i < CommandCard::kSlots && !over_cell; ++i) {
            const HudRect c = hud_command_cell(view_w, view_h, i, console);
            over_cell = c.w() > 0 && mx >= float(c.x0) && mx < float(c.x1) && my >= float(c.y0) && my < float(c.y1);
        }
        if (!over_cell) return std::nullopt;
    }
    std::vector<BuildCardEntry> builds;
    std::vector<AbilityCardEntry> abils;
    std::vector<TrainCardEntry> trains;
    std::vector<SubmenuCardEntry> submenus;
    const CommandCard card = compose_command_card_cached(builds, abils, trains, submenus);
    for (int i = 0; i < CommandCard::kSlots; ++i) {
        const CommandButton& btn = card.slots[i];
        if (btn.state == ButtonState::Empty) continue;
        const HudRect c = hud_command_cell(view_w, view_h, i, console);
        if (c.w() <= 0) continue;
        if (mx < float(c.x0) || mx >= float(c.x1) || my < float(c.y0) || my >= float(c.y1)) continue;
        TooltipInfo t;
        t.name = btn.name;
        t.hotkey = btn.hotkey;
        for (const TrainCardEntry& e : trains)
            if (e.slot == i) {
                t.minerals = e.minerals;
                t.gas = e.gas;
                t.build_time = float(e.time.to_double());
                if (cat_)
                    if (auto d = cat_->button_tooltip(e.unit)) t.description = std::move(*d);
                if (cat_ && !OMC_ENV_ONCE("OMC_CARD_TOOLTIP_BOX_OLD")) {
                    static const bool one_old = std::getenv("OMC_SQUAD_SUPPLY_TIP_OLD") != nullptr;
                    const double food = data::unit_cost(*cat_, e.unit).supply.to_double() * (one_old ? 1 : e.count);
                    if (food > 0 && std::fabs(food - std::round(food)) < 1e-6) t.supply = int(std::lround(food));
                }
                break;
            }
        for (const BuildCardEntry& e : builds)
            if (e.slot == i) {
                t.minerals = e.minerals;
                t.gas = e.gas;
                t.build_time = float(e.time.to_double());
                if (cat_)
                    if (auto d = cat_->button_tooltip(e.unit)) t.description = std::move(*d);
                break;
            }
        static const bool kTipCostOld = std::getenv("OMC_CARD_TOOLTIP_COST_OLD") != nullptr;
        std::string unmet_req;
        for (const AbilityCardEntry& e : abils)
            if (e.slot == i) {
                if (cat_ && !e.face.empty())
                    if (auto d = cat_->button_tooltip(e.face)) t.description = std::move(*d);
                if (cat_ && !kTipCostOld) {
                    const data::Catalog::Entry* ce = cat_->find("CAbil", e.ability);
                    const std::string tag = ce ? ce->tag : std::string();
                    if (tag == "CAbilResearch") {
                        const data::Catalog::ResearchInfo ri = cat_->research_slot_info(e.ability, e.command);
                        if (ri.found) {
                            t.minerals = ri.minerals;
                            t.gas = ri.gas;
                            t.build_time = float(ri.time);
                        }
                    } else if (tag == "CAbilMorph" || tag == "CAbilMorphPlacement") {
                        if (e.command != "Cancel") {
                            const data::Catalog::MorphAbilityCost mc = cat_->morph_ability_cost(e.ability);
                            t.minerals = mc.minerals;
                            t.gas = mc.gas;
                            if (const auto ms = cat_->morph_spec(e.ability); ms && mc.found) t.build_time = float(ms->morph_time);
                        }
                    } else if (tag == "CAbilArmMagazine" && !cat_->calldown_magazine(e.ability)) {
                        const std::uint32_t lead = human_lead_caster();
                        if (lead < world_.units().size())
                            if (const auto mag = cat_->interceptor_magazine_of(world_.unit(lead).catalog_id);
                                mag && mag->ability == e.ability) {
                                t.minerals = mag->minerals;
                                t.gas = mag->gas;
                                t.build_time = float(mag->build_time);
                            }
                    } else if (tag == "CAbilSpecialize") {
                        if (const auto row = cat_->ability_info_row(e.ability, e.command)) {
                            t.minerals = row->minerals;
                            t.gas = row->gas;
                            t.build_time = float(row->time);
                        }
                    } else if (e.command != "Cancel") {
                        const std::uint32_t lead = human_lead_caster();
                        const sim::Fixed cost = lead < world_.units().size() ? order_rules_.unit_energy_cost(ctx_, world_.units()[lead], e.ability)
                                                                             : order_rules_.player_energy_cost(ctx_, cfg_.human_player, e.ability);
                        t.energy = int(cost.to_double() + 0.5);
                    }
                    if (!e.requirement_met)
                        unmet_req = data::unmet_requirement_text(*cat_, cat_->button_requirement(e.ability, e.command),
                                                                 human_tech_state(human_lead_caster()));
                }
                break;
            }
        if (btn.state == ButtonState::Disabled) {
            bool tech_met = true, found = false;
            for (const TrainCardEntry& e : trains)
                if (e.slot == i) { tech_met = e.tech_met; found = true; break; }
            if (!found)
                for (const BuildCardEntry& e : builds)
                    if (e.slot == i) { tech_met = e.tech_met; found = true; break; }
            if (!kTipCostOld && cat_) {
                if (const std::string* lab = cat_->strings().find("UI/Requires_Colon"); lab && !lab->empty()) t.requires_label = *lab + " ";
                if (unmet_req.empty() && !tech_met) {
                    for (const TrainCardEntry& e : trains)
                        if (e.slot == i && e.producer < world_.units().size())
                            for (const data::Catalog::TrainProduct& tp : cat_->unit_train_products(world_.unit(e.producer).catalog_id))
                                if (tp.unit == e.unit && unmet_req.empty())
                                    unmet_req = data::unmet_requirement_text(*cat_, tp.requirement, human_tech_state(e.producer));
                    for (const BuildCardEntry& e : builds)
                        if (e.slot == i && e.worker < world_.units().size())
                            for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(world_.unit(e.worker).catalog_id))
                                if (bp.unit == e.unit && unmet_req.empty())
                                    unmet_req = data::unmet_requirement_text(*cat_, bp.requirement, human_tech_state(e.worker));
                }
                t.requirement = unmet_req;
            } else if (!tech_met) {
                t.requirement = "requirements not met";
            } else if (cfg_.human_player >= 0) {
                const sim::Player& hp = world_.player(cfg_.human_player);
                if (hp.minerals < t.minerals && hp.gas < t.gas)
                    t.requirement = "not enough resources";
                else if (hp.minerals < t.minerals)
                    t.requirement = "not enough minerals";
                else if (hp.gas < t.gas)
                    t.requirement = "not enough vespene gas";
            }
        }
        return t;
    }
    return std::nullopt;
}

std::vector<EquipmentEntry> MeleeGame::equipment_for(int player, const sim::Unit* body) const {
    std::vector<EquipmentEntry> out;
    if (player < 0 || !cat_) return out;
    const data::UpgradeCatalog* ups = ctx_.research ? ctx_.research->upgrades() : nullptr;
    auto line_covers_body = [body, ups](const std::string& up_id) {
        if (data::is_script_write(up_id)) return false;
        if (!body || !ups) return true;
        for (const data::UpgradeEffect& e : ups->resolve(up_id)) {
            if ((e.catalog == "Unit" || e.catalog == "Actor") && e.entry == body->catalog_id) return true;
            if (e.catalog == "Weapon" && !e.entry.empty() &&
                (e.entry == body->wpn_id || e.entry == body->wpn2_id))
                return true;
        }
        return false;
    };
    auto base_cell = [&](const std::string& key, const std::optional<std::string>& icon) {
        if (!icon || icon->empty()) return;
        EquipmentEntry e;
        e.line = key;
        e.level = 0;
        e.icon = *icon;
        out.push_back(e);
    };
    if (body) {
        base_cell("LifeArmor", cat_->scalar("CActorUnit", body->catalog_id, "LifeArmorIcon"));
        if (body->shields_max.raw() > 0) base_cell("ShieldArmor", cat_->scalar("CActorUnit", body->catalog_id, "ShieldArmorIcon"));
        if (!body->wpn_id.empty()) base_cell("Weapon:" + body->wpn_id, cat_->scalar("CWeapon", body->wpn_id, "Icon"));
        if (!body->wpn2_id.empty() && body->wpn2_id != body->wpn_id)
            base_cell("Weapon:" + body->wpn2_id, cat_->scalar("CWeapon", body->wpn2_id, "Icon"));
    }
    const std::size_t base_count = out.size();
    for (const std::string& id : world_.researched(player)) {
        if (!line_covers_body(id)) continue;
        std::size_t end = id.size();
        while (end > 0 && id[end - 1] >= '0' && id[end - 1] <= '9') --end;
        int level = 0;
        for (std::size_t i = end; i < id.size(); ++i) level = level * 10 + (id[i] - '0');
        if (level <= 0) level = 1;
        if (body && ups && base_count) {
            bool raised = false;
            for (const data::UpgradeEffect& e : ups->resolve(id)) {
                std::string key;
                if (e.catalog == "Actor" && e.entry == body->catalog_id && e.field == "LifeArmorIcon") key = "LifeArmor";
                else if (e.catalog == "Actor" && e.entry == body->catalog_id && e.field == "ShieldArmorIcon") key = "ShieldArmor";
                else if (e.catalog == "Weapon" && e.field == "Icon" && (e.entry == body->wpn_id || e.entry == body->wpn2_id)) key = "Weapon:" + e.entry;
                if (key.empty()) continue;
                for (std::size_t q = 0; q < base_count; ++q)
                    if (out[q].line == key) {
                        if (level > out[q].level) {
                            out[q].level = level;
                            if (!e.value.empty()) out[q].icon = e.value;
                        }
                        raised = true;
                    }
            }
            if (raised) continue;
        }
        std::string line = id.substr(0, end);
        if (line.size() > 5 && line.compare(line.size() - 5, 5, "Level") == 0) line.resize(line.size() - 5);
        auto it = out.begin();
        for (; it != out.end(); ++it)
            if (it->line == line) break;
        auto icon_of = [this](const std::string& up) {
            if (auto ic = cat_->scalar("CUpgrade", up, "Icon"); ic && !ic->empty()) return *ic;
            if (auto ic = cat_->button_icon(up)) return *ic;
            return std::string();
        };
        if (it == out.end()) {
            EquipmentEntry e;
            e.line = line;
            e.level = level;
            e.icon = icon_of(id);
            out.push_back(e);
        } else if (level > it->level) {
            it->level = level;
            it->icon = icon_of(id);
        }
    }
    std::sort(out.begin() + std::ptrdiff_t(base_count), out.end(), [](const EquipmentEntry& a, const EquipmentEntry& b) {
        return a.line < b.line;
    });
    return out;
}

void MeleeGame::pause_menu_rects(std::uint32_t view_w, std::uint32_t view_h, PauseRect& resume,
                                 PauseRect& quit) const {
    if (ui_store_ && view_w && view_h) {
        if (const HudPauseRects* pr = hud_pause_rects(*ui_store_, float(view_w) / float(view_h), replay_drive_, end_game_.open, end_items())) {
            const PauseMenuView v = pause_menu_view(pr->panel, view_w, view_h, pause_menu_finger_px(view_h));
            const double sc = double(v.k), ox = double(v.x) + 0.5, oy = double(v.y) + 0.5;
            auto at = [sc, ox, oy](const HudAuthoredRects::R& r) {
                return PauseRect{int(r.x0 * sc + ox), int(r.y0 * sc + oy), int(r.x1 * sc + ox), int(r.y1 * sc + oy)};
            };
            resume = at(pr->resume);
            quit = at(pr->quit);
            if (resume.y0 != quit.y0 || resume.x0 != quit.x0) return;
        }
    }
    const int bw = 320, bh = 56, gap = 20;
    const int cx = int(view_w) / 2;
    const int cy = int(view_h) / 2;
    const int x0 = cx - bw / 2;
    resume = {x0, cy - bh - gap / 2, x0 + bw, cy - gap / 2};
    quit = {x0, cy + gap / 2, x0 + bw, cy + gap / 2 + bh};
}

MeleeGame::PauseRects MeleeGame::pause_rects_all(std::uint32_t view_w, std::uint32_t view_h) const {
    PauseRects out;
    pause_menu_rects(view_w, view_h, out.resume, out.quit);
    bool settings_placed = false;
    if (ui_store_ && view_w && view_h)
        if (const HudPauseRects* pr = hud_pause_rects(*ui_store_, float(view_w) / float(view_h), replay_drive_, end_game_.open, end_items())) {
            const PauseMenuView v = pause_menu_view(pr->panel, view_w, view_h, pause_menu_finger_px(view_h));
            const double sc = double(v.k), ox = double(v.x) + 0.5, oy = double(v.y) + 0.5;
            auto at = [sc, ox, oy](const HudAuthoredRects::R& r) {
                return PauseRect{int(r.x0 * sc + ox), int(r.y0 * sc + oy), int(r.x1 * sc + ox), int(r.y1 * sc + oy)};
            };
            if (pr->save.ok()) { out.save = at(pr->save); out.has_save = true; }
            if (pr->load.ok()) { out.load = at(pr->load); out.has_load = true; }
            if (pr->pause.ok()) { out.pause = at(pr->pause); out.has_pause = true; }
            if (pr->messages.ok()) { out.messages = at(pr->messages); out.has_messages = true; }
            if (pr->achievements.ok() && on_achievements_) { out.achievements = at(pr->achievements); out.has_achievements = true; }
            if (pr->levels.ok()) out.levels = at(pr->levels);
            if (pr->quit_campaign.ok()) {
                if (pr->restart.ok()) out.restart = at(pr->restart);
                out.quit_campaign = at(pr->quit_campaign);
                out.has_end_rows = true;
            }
            if (pr->settings.ok() && at(pr->resume).y0 == out.resume.y0) {
                out.settings = at(pr->settings);
                settings_placed = true;
            }
        }
    if (!settings_placed) {
        const int h = out.resume.y1 - out.resume.y0;
        const int gap = std::max(4, (out.quit.y0 - out.resume.y1) > 0 ? out.quit.y0 - out.resume.y1 : 20);
        out.settings = {out.resume.x0, out.resume.y0 - gap - h, out.resume.x1, out.resume.y0 - gap};
    }
    out.has_settings = bool(on_settings_) && !end_game_.open;
    return out;
}
HudPass MeleeGame::hud_pass(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, render::FrameProfLap& lap) {
    HudPass pass{{out, view_w, view_h, hud_blit::old_path(), hud_.resample()}, lap, camera_, fog_view_, armed_, pointer_, order_rules_,
                 scene_.driver, layout_, mission_view_.presentation, messages_, groups_, hud_buttons_, hud_ui_, mouse_x_, mouse_y_, alt_held_, warming_,
                 std::max(0, cfg_.human_player), human_race(), outcome_};
    pass.info_off = mission_view_.presentation.hides(UiFrame::Info);
    pass.alerts_off = mission_view_.presentation.hides(UiFrame::Alerts) || !player_options().alerts;
    pass.alert_panel = cfg_.human_player >= 0 && ui_store_ && cat_ && hud_authored_ && hud_authored_->alert.ok();
    if (selection_.size() != 1 || selection_[0] >= world_.units().size()) return pass;
    pass.single = selection_[0];
    const sim::Unit& u = world_.unit(pass.single);
    static const bool kForeignOld = std::getenv("OMC_FOREIGN_PANE_OLD") != nullptr;
    const bool seen = fog_view_.reveal || !fog_view_.ground_on || fog_view_.vision.width() <= 0 || fog_view_.vision.state_at(u.x, u.y) == sim::Visibility::Visible;
    pass.foreign = !kForeignOld && u.alive && u.player != cfg_.human_player && cfg_.human_player >= 0 && (u.player >= 0 || u.resource_left <= 0) && seen;
    if (pass.foreign || (u.alive && u.player == cfg_.human_player)) pass.own_single = pass.single;
    return pass;
}

Control MeleeGame::overlay_control(const HudPass& pass) const {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    return make_control(camera_.control.view_proj(float(view_w) / float(view_h)), view_w, view_h, pass.viewed);
}

void MeleeGame::overlay_counts(HudPass& pass) {
    HudContent& content = pass.content;
    content.game_seconds = world_.tick() / sim::World::kTicksPerSecond;
    content.idle_workers = idle_worker_count();
    content.army_units = army_unit_count();
    content.warp_gates_ready = ready_warp_gate_count();
    if (mission_view_.presentation.hides(UiFrame::Clock)) content.game_seconds = -1;
    if (mission_view_.presentation.hides(UiFrame::IdleWorkers)) content.idle_workers = 0;
    if (mission_view_.presentation.hides(UiFrame::ArmySelect)) content.army_units = 0;
    if (mission_view_.presentation.hides(UiFrame::WarpIn)) content.warp_gates_ready = 0;
    if (const std::uint32_t lead = pass.foreign ? pass.single : cast_lead(); lead < world_.units().size()) {
        const Unit& lu = world_.unit(lead);
        content.equipment = equipment_for(lu.player, &lu);
        if (selection_.size() == 1 && !pass.foreign && !pane_queue(lead).empty()) content.equipment.clear();
        if (selection_.size() > 1 && !OMC_ENV_ONCE("OMC_NO_GROUP_PORTRAIT")) content.equipment.clear();
        clear_undrawn_equipment(content.equipment, ui_store_ && selection_.size() == 1 && lu.alive && (pass.foreign || lu.player == cfg_.human_player),
                                [this](const std::string& icon) { return icons_.get(*ui_store_, icon).ok(); });
        if (pass.info_off) content.equipment.clear();
        hud_.equipment = content.equipment;
        content.lead_kills = pass.info_off ? 0 : lu.kills;
        if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE"))
            std::fprintf(stderr, "equipment: lead %s cells %zu%s%s rect ok %d\n", lu.catalog_id.c_str(), content.equipment.size(),
                         content.equipment.empty() ? "" : " first ", content.equipment.empty() ? "" : content.equipment[0].icon.c_str(),
                         int(hud_authored_ && hud_authored_->equipment.ok()));
    } else if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE") && !selection_.empty()) {
        std::fprintf(stderr, "equipment: no cast lead for a selection of %zu\n", selection_.size());
    }
}

void MeleeGame::overlay_map(HudPass& pass, const std::vector<std::uint32_t>& ordered) {
    hud_.fill_content(ctx_, pass);
    overlay_counts(pass);
    fog_view_.minimap_content(ctx_, pass.content);
    hud_.fill_minimap(ctx_, pass);
    CameraFootprint cam;
    if (camera_.map_w > 0.0f && camera_.map_h > 0.0f) {
        Control flat = overlay_control(pass);
        if (!OMC_ENV_ONCE("OMC_MINIMAP_QUAD_TERRAIN_HIT")) flat.set_ground_height(nullptr);
        cam = hud_.camera_quad(ctx_, pass, flat);
    }
    fog_view_.ensure_terrain(ctx_);
    fog_view_.update(ctx_, camera_, pass.viewed);
    MinimapBackdrop backdrop;
    backdrop.extent = camera_.minimap_extent();
    hud_.trace_map(pass);
    fog_view_.lay_terrain(camera_, backdrop);
    hud_minimap_apply(pass.content, backdrop);
    if (!fog_view_.cells.empty()) {
        backdrop.fog = &fog_view_.cells;
        backdrop.fw = fog_view_.cells_w;
        backdrop.fh = fog_view_.cells_h;
        backdrop.viewer_player = cfg_.human_player;
    }
    pass.lap.lap("ov.minimap");
    ensure_console_texture(pass.pen.view_w, pass.pen.view_h);
    refresh_hud_layout(pass.pen.view_w, pass.pen.view_h);
    hud_.lay_out(ctx_, pass, ordered);
    hud_.render_frame(ctx_, pass, cam, backdrop);
    if (pass.own_single == sim::kNoTarget || pass.info_off) return;
    if (!pass.foreign) pass.queue = pane_queue(pass.own_single);
    pass.attributes = unit_attribute_names(world_.unit(pass.own_single));
}

bool MeleeGame::overlay_hover_hidden(std::uint32_t hov) const {
    if (hov >= world_.units().size() || fog_view_.reveal || cfg_.human_player < 0 || fog_view_.vision.width() <= 0) return false;
    const Unit& hu = world_.units()[hov];
    if (hu.player != cfg_.human_player &&
        !hud_fog_body_drawn(fog_body_state(hu.player, int(fog_view_.vision.state_at(hu.x, hu.y)), fog_view_.hidden_black), FogVisibility(hu.fog_visibility)))
        return true;
    static const bool kHoverLeakOld = std::getenv("OMC_FOG_LEAK_OLD") != nullptr || std::getenv("OMC_FOG_SNAPSHOT_OLD") != nullptr;
    return !kHoverLeakOld && fog_view_.ground_on && hu.player >= 0 && hu.player != cfg_.human_player &&
           !world_.are_allied(hu.player, cfg_.human_player) && FogVisibility(hu.fog_visibility) != FogVisibility::Visible &&
           fog_view_.vision.state_at(hu.x, hu.y) != sim::Visibility::Visible && fog_view_.snapshots.find(hov) == fog_view_.snapshots.end();
}

void MeleeGame::overlay_hover(HudPass& pass, std::vector<std::uint32_t>& shown) {
    static const bool kNoHover = std::getenv("OMC_NO_HOVER") != nullptr;
    pointer_.hover_unit = sim::kNoTarget;
    if (!kNoHover && cfg_.human_player >= 0 && !hud_buttons_.at(mouse_x_, mouse_y_) &&
        !hud_covers_point(pass.pen.view_w, pass.pen.view_h, console_tex_.ok() ? &pass.console : nullptr, mouse_x_, mouse_y_)) {
        const Control hctrl = overlay_control(pass);
        const ScreenPoint mp{mouse_x_, mouse_y_};
        std::uint32_t hov = OMC_ENV_ONCE("OMC_CLICK_PICK_OLD") ? hctrl.pick_own(world_, mp) : click_select_at(hctrl, mp);
        if (hov == sim::kNoTarget && OMC_ENV_ONCE("OMC_CLICK_PICK_OLD")) hov = hctrl.pick_target(world_, mp);
        if (hov < world_.units().size() && !overlay_hover_hidden(hov)) {
            pointer_.hover_unit = hov;
            if (!world_.units()[hov].no_select() && std::find(shown.begin(), shown.end(), hov) == shown.end()) shown.push_back(hov);
        }
    }
    pass.lap.lap("ov.hover");
}

void MeleeGame::overlay_world(HudPass& pass) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    std::vector<std::uint32_t> shown = selection_;
    overlay_hover(pass, shown);
    hud_.render_status(ctx_, pass, shown, scene_.display_h_cache);
    const Control ctrl = overlay_control(pass);
    const bool veil = HudView::veiled(ctx_, pass);
    const bool banded = !pass.pen.blit_old && !veil && !mission_view_.presentation.covers() && mission_view_.marks.empty();
    if (banded) out.resize(std::size_t(view_w) * view_h * 4);
    else { OMC_PROF_SCOPE("ov.clear"); out.assign(std::size_t(view_w) * view_h * 4, 0); }
    if (mission_view_.presentation.covers()) presentation_draw(view_w, view_h, out, true);
    if (veil) HudView::draw_veil(ctx_, pass, ctrl);
    pass.lap.lap("ov.fog");
    if (banded) {
        hud_.compose_banded(pass);
    } else {
        OMC_PROF_SCOPE("ov.alpha_over");
        hud_.compose_status(pass);
        if (!mission_view_.marks.empty()) mission_marks_draw(view_w, view_h, out);
        hud_.compose_frame(pass);
    }
    pass.lap.lap("ov.compose");
    if (pointer_.dragging)
        pass.pen.box(int(pointer_.drag_x0), int(pointer_.drag_y0), int(mouse_x_), int(mouse_y_), 80, 235, 110);
    const std::vector<HudView::HarvestSpot> spots = HudView::harvest_spots(ctx_, pass, ctrl);
    HudView::draw_placement(ctx_, pass, ctrl);
    static const bool kWaypointPathOld = std::getenv("OMC_WAYPOINT_PATH_OLD") != nullptr;
    if (!kWaypointPathOld && cfg_.human_player >= 0) draw_order_paths(view_w, view_h, out, ctrl, &pass.console);
    if (kWaypointPathOld && cfg_.human_player >= 0) hud_.draw_paths_old(ctx_, pass, ctrl);
    pass.lap.lap("ov.labels");
    overlay_panes(pass, spots);
}

void MeleeGame::overlay_panes(HudPass& pass, const std::vector<HudView::HarvestSpot>& spots) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    hud_.draw_group_portrait(ctx_, pass);
    hud_.draw_unit(ctx_, pass);
    hud_.draw_progress(ctx_, pass);
    pass.lap.lap("ov.unit_pane");
    hud_.draw_resource_icons(ctx_, pass);
    if (player_options().worker_status) hud_.draw_harvest_labels(ctx_, pass, spots);
    pass.lap.lap("ov.resources");
    refresh_hud_buttons(view_w, view_h);
    hud_.draw_console_widgets(ctx_, pass);
    tips_draw(pass);
    hud_.draw_control_groups(ctx_, pass);
    hud_.draw_alerts(ctx_, pass);
    hud_.draw_page_buttons(ctx_, pass);
    hud_.draw_group_pane(ctx_, pass);
    std::vector<bool> hero_cells;
    for (std::uint32_t id : pass.group_pane) hero_cells.push_back(unit_is_hero(world_.unit(id)));
    if (ui_store_) hero_cells_draw(out, view_w, view_h, &pass.console, hero_cells);
    hero_buttons_draw(view_w, view_h, out);
    hud_.draw_behaviors(ctx_, pass);
    hud_.draw_single_slots(ctx_, pass);
}

HudCardMark MeleeGame::card_mark(int slot, const CommandButton& btn, const std::vector<AbilityCardEntry>& abils) {
    HudCardMark mark{btn.autocast, btn.cooldown};
    if (!cast_policy_ || !cat_ || btn.state == ButtonState::Empty) return mark;
    for (const AbilityCardEntry& ab : abils) {
        if (ab.slot != slot || ab.ability.empty()) continue;
        if (hangar_auto_build_shown(ab.ability)) mark.autocast = true;
        if (hud_catalog_.autocast_offered(*cat_, ab.ability))
            for (std::uint32_t id : selection_)
                if (autocast_state(id, ab.ability)) { mark.autocast = true; break; }
        mark.cooldown = std::max({mark.cooldown, card_cooldown_shown(ab.ability), script_orders_.cooldown_shown(ctx_, selection_, ab.ability, ab.command)});
        break;
    }
    return mark;
}

void MeleeGame::overlay_card(HudPass& pass) {
    if (cfg_.human_player >= 0 && ui_store_) {
        std::vector<BuildCardEntry> builds;
        std::vector<AbilityCardEntry> abils;
        std::vector<TrainCardEntry> trains;
        std::vector<SubmenuCardEntry> submenus;
        const CommandCard card = compose_command_card_cached(builds, abils, trains, submenus);
        pass.lap.lap("ov.card_compose");
        std::array<HudCardMark, CommandCard::kSlots> marks;
        const int shown = mission_view_.presentation.hides(UiFrame::CommandCard) ? 0 : CommandCard::kSlots;
        for (int i = 0; i < shown; ++i) {
            marks[std::size_t(i)] = card_mark(i, card.slots[i], abils);
            marks[std::size_t(i)].lit = card_button_lit(i, card.slots[i]);
        }
        hud_.draw_card(ctx_, pass, card, marks);
        if (!pause_menu_open_ && player_options().tooltips)
            hud_.draw_tooltip(ctx_, pass, hovered_card_tooltip(pass.pen.view_w, pass.pen.view_h, mouse_x_, mouse_y_, &pass.console));
    }
    pass.lap.lap("ov.command_card");
    if (!warming_) render::mem_lap_marks() = false;
}

void MeleeGame::pause_menu_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), 0, 0, 0, theme::kAlphaScrim);
    PauseRect resume, quit;
    pause_menu_rects(view_w, view_h, resume, quit);
    const PauseRects all = pause_rects_all(view_w, view_h);
    const int top_row = all.has_settings ? std::min(resume.y0, all.settings.y0) : resume.y0;
    int px0 = resume.x0 - 30, py0 = top_row - 90, px1 = resume.x1 + 30, py1 = quit.y1 + 30;
    if (ui_store_ && view_w && view_h)
        if (const HudPauseRects* pr = hud_pause_rects(*ui_store_, float(view_w) / float(view_h), replay_drive_, end_game_.open, end_items())) {
            const PauseMenuView v = pause_menu_view(pr->panel, view_w, view_h, pause_menu_finger_px(view_h));
            px0 = int(pr->panel.x0 * v.k + v.x + 0.5f); py0 = int(pr->panel.y0 * v.k + v.y + 0.5f);
            px1 = int(pr->panel.x1 * v.k + v.x + 0.5f); py1 = int(pr->panel.y1 * v.k + v.y + 0.5f);
            if (all.has_settings && all.settings.y0 < py0 + 60) py0 = all.settings.y0 - 90;
        }
    draw::vgrad(out, view_w, view_h, px0, py0, px1, py1, theme::kSurfaceRaised.r, theme::kSurfaceRaised.g, theme::kSurfaceRaised.b,
                theme::kSurface.r, theme::kSurface.g, theme::kSurface.b, 255, 255);
    draw::box_a(out, view_w, view_h, px0, py0, px1, py1, theme::kBorderStrong.r, theme::kBorderStrong.g, theme::kBorderStrong.b, 255);
    const std::string title = "GAME MENU";
    static const bool text_leak = std::getenv("OMC_PAUSE_TEXT_LEAK") != nullptr;
    const bool sized = ui_store_ && !text_leak;
    const int saved_pause_px = draw::forced_font_px();
    const double psc = double(view_h) / double(ref_height());
    const int label_px = sized ? std::max(6, int(20.0 * psc + 0.5)) : draw::font_px_for(2);
    const int title_px = sized ? std::max(6, int(24.0 * psc + 0.5)) : draw::font_px_for(3);
    int first_row_y = top_row;
    if (sized) {
        first_row_y = std::min(top_row, quit.y0);
        if (all.has_load) first_row_y = std::min(first_row_y, all.load.y0);
        if (all.has_save) first_row_y = std::min(first_row_y, all.save.y0);
        draw::set_forced_font_px(title_px);
    }
    draw::text(out, view_w, view_h, (px0 + px1 - draw::text_w(title, 3)) / 2,
               sized ? py0 + std::max(4, (first_row_y - py0 - title_px) / 2) : py0 + std::max(12, (top_row - py0 - ui::kFontH * 3) / 2),
               title, 3, theme::kTextHi.r, theme::kTextHi.g, theme::kTextHi.b);
    if (sized) draw::set_forced_font_px(label_px);
    const PauseRect* rects[5] = {&all.load, &all.save, &all.settings, &resume, &quit};
    const char* labels[5] = {"LOAD GAME", "SAVE GAME", "SETTINGS", "RESUME GAME", "QUIT GAME"};
    for (int i = 0; i < 5; ++i) {
        if ((i == 0 && !all.has_load) || (i == 1 && !all.has_save) || (i == 2 && !all.has_settings)) continue;
        const PauseRect& r = *rects[i];
        const bool hot = mouse_x_ >= float(r.x0) && mouse_x_ < float(r.x1) &&
                         mouse_y_ >= float(r.y0) && mouse_y_ < float(r.y1);
        const bool is_quit = i == 4;
        draw::vgrad(out, view_w, view_h, r.x0, r.y0, r.x1, r.y1, theme::kMenuBtnTop.r, theme::kMenuBtnTop.g, theme::kMenuBtnTop.b,
                    theme::kMenuBtnBottom.r, theme::kMenuBtnBottom.g, theme::kMenuBtnBottom.b, 255, 255);
        const theme::Rgb edge = hot ? theme::kAccent : is_quit ? theme::kBorderQuit : theme::kBorderCtl;
        draw::box_a(out, view_w, view_h, r.x0, r.y0, r.x1, r.y1, edge.r, edge.g, edge.b, 255);
        const theme::Rgb ink = hot ? theme::kTextHi : theme::kTextBody;
        draw::text(out, view_w, view_h, r.x0 + (r.x1 - r.x0 - draw::text_w(labels[i], 2)) / 2,
                   r.y0 + (r.y1 - r.y0 - (sized ? label_px : ui::kFontH * 2)) / 2, labels[i], 2, ink.r, ink.g, ink.b);
    }
    draw::set_forced_font_px(saved_pause_px);
}

void MeleeGame::pause_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (pause_menu_open_ && !shell_covers_menu_ && !pause_dialog_draw(view_w, view_h, out)) pause_menu_draw(view_w, view_h, out);
}

void MeleeGame::overlay_menus(HudPass& pass) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    if (replay_drive_ && !shell_covers_replay_banner_) {
        char rb[40];
        std::snprintf(rb, sizeof(rb), "REPLAY  %d/%d", world_.tick(), replay_.total);
        const int tw = draw::text_w(rb, 2);
        pass.pen.text((int(view_w) - tw) / 2, 6, rb, 2, 255, 210, 90);
    }
    ping_text_draw(view_w, view_h, out);
    hud_chat_draw(view_w, view_h, out, [&pass](const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1) { pass.pen.icon(ic, x0, y0, x1, y1); });
    hud_help_draw(view_w, view_h, out);
    mission_text_draw(view_w, view_h, out);
    if (mission_view_.presentation.letterbox > 0.0f) presentation_draw(view_w, view_h, out, false);
    hud_menu_draw(view_w, view_h, out);
    pause_overlay(view_w, view_h, out);
    message_log_draw(view_w, view_h, out);
}

void MeleeGame::build_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    OMC_PROF_SCOPE("build_overlay");
    if (hud_blit::old_path() || !view_w || !view_h) out.clear();
    if (!view_w || !view_h) return;
    if (!warming_ && hud_.first_mark_due()) render::mem_mark("first frame: step (sim, scene, world models)");
    if (!warming_) IconAtlas::next_frame();
    if (help_glue_) help_glue_->end_frame();
    if (!warming_) warm_selection_assets(view_w, view_h);
    if (!warming_ && hud_.take_first_mark()) {
        render::mem_mark("first overlay: selection warm-up (portraits, panes)");
        render::mem_lap_marks() = render::mem_mark_fn() != nullptr;
    }
    if (!warming_) hud_.prefetch_queued(ctx_);
    hud_.begin_frame(ctx_);
    if (mission_view_.presentation.console_hidden && mission_view_.hooks.window_covers) return room_overlay(view_w, view_h, out);
    if (mission_view_.presentation.console_hidden) {
        out.assign(std::size_t(view_w) * view_h * 4, 0);
        presentation_draw(view_w, view_h, out, false);
        room_overlay(view_w, view_h, out);
        pause_overlay(view_w, view_h, out);
        message_log_draw(view_w, view_h, out);
        return;
    }
    render::FrameProfLap lap;
    rebuild_subgroups();
    lap.lap("ov.subgroups");
    if (!warming_) render::frame_prof_count("sel.size", double(selection_.size()));
    HudPass pass = hud_pass(view_w, view_h, out, lap);
    const std::vector<std::uint32_t> ordered = subgroup_ordered_selection();
    pass.content = HudModel::build(world_, pass.viewed, ordered);
    lap.lap("ov.model");
    overlay_map(pass, ordered);
    overlay_world(pass);
    overlay_card(pass);
    overlay_menus(pass);
}

std::uint64_t MeleeGame::standing_hud(std::uint32_t view_w, std::uint32_t view_h) const {
    if (!menu_stops_clock() || hud_ui_.chat.open || !hud_ui_.chat.lines.empty()) return 0;
    ui::PaintHash h;
    std::uint64_t ms = 0;
    std::memcpy(&ms, &clock_ms_, sizeof ms);
    h.add(view_w, view_h, ms, world_.tick(), mission_view_.hooks.bar_on_top, selection_.size());
    h.reals(mouse_x_, mouse_y_);
    for (const std::uint32_t id : selection_) h.add(id);
    return h.h | 1u;
}

void MeleeGame::ensure_console_texture(std::uint32_t view_w, std::uint32_t view_h) {
    static const bool kFromHallOld = std::getenv("OMC_HUD_RACE_FROM_HALL_OLD") != nullptr;
    const bool race_open = console_race_assets() && cfg_.human_player >= 0 && world_.tick() < sim::World::kTicksPerSecond && hall_race() < 0 &&
                           (kFromHallOld || std::size_t(cfg_.human_player) >= replay_.log.player_races.size());
    hud_.ensure_console(ctx_, human_race(), race_open, view_w, view_h);
}

void MeleeGame::make_hud_ahead(int race, std::uint32_t view_w, std::uint32_t view_h) {
    if (!ui_store_ || !view_w || !view_h || cfg_.human_player < 0) return;
    if (race < 0 || race > 2) race = human_race();
    hud_.ensure_console(ctx_, race, false, view_w, view_h);
    refresh_hud_layout(view_w, view_h);
    hud_.make_ahead(ctx_, race);
    icons_.get(*ui_store_, cues().path.texture);
}

}

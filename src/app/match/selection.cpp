#include "match_internal.hpp"

namespace omc::app {

int MeleeGame::hall_race() const {
    if (cfg_.human_player < 0 || size_t(cfg_.human_player) >= layout_.players.size()) return -1;
    const std::uint32_t depot = layout_.players[size_t(cfg_.human_player)].base.depot;
    if (depot >= world_.units().size()) return -1;
    const std::string& id = world_.units()[depot].catalog_id;
    return race_index(cat_, id, id);
}

std::string MeleeGame::human_gas_structure() const {
    const int r = hall_race();
    return r == 2 ? "Extractor" : r == 1 ? "Assimilator" : "Refinery";
}

std::string MeleeGame::human_town_hall() const {
    const int r = hall_race();
    return r == 2 ? "Hatchery" : r == 1 ? "Nexus" : "CommandCenter";
}

bool MeleeGame::human_is_protoss() const { return hall_race() == 1; }

int MeleeGame::human_race() const {
    static const bool kFromHallOld = std::getenv("OMC_HUD_RACE_FROM_HALL_OLD") != nullptr;
    if (!kFromHallOld && cfg_.human_player >= 0 && std::size_t(cfg_.human_player) < replay_.log.player_races.size()) {
        const int slot = int(replay_.log.player_races[std::size_t(cfg_.human_player)]);
        if (slot >= 0 && slot <= 2) return slot;
    }
    const int r = hall_race();
    return r < 0 ? 0 : r;
}

std::uint32_t MeleeGame::selected_training_producer() const {
    if (cfg_.human_player < 0) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (world_.queue_count(id) > 0) return id;
    }
    return sim::kNoTarget;
}

std::vector<std::uint32_t> MeleeGame::selected_cancel_eggs() const {
    std::vector<std::uint32_t> out;
    static const bool kEggCancelOld = std::getenv("OMC_EGG_CANCEL_OLD") != nullptr;
    if (kEggCancelOld || cfg_.human_player < 0) return out;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player) continue;
        if (world_.egg_pending(id)) out.push_back(id);
    }
    return out;
}

std::uint32_t MeleeGame::selected_constructing_building() const {
    if (cfg_.human_player < 0) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || !u.constructing) continue;
        if (u.speed.raw() != 0) continue;
        return id;
    }
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::selected_liberator() const {
    if (cfg_.human_player < 0) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.catalog_id == "Liberator") return id;
    }
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::selected_liberator_ag() const {
    if (cfg_.human_player < 0) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.catalog_id == "LiberatorAG") return id;
    }
    return sim::kNoTarget;
}

std::vector<std::uint32_t> MeleeGame::selected_merge_templar() const {
    std::vector<std::uint32_t> out;
    if (cfg_.human_player < 0 || !cat_) return out;
    for (std::uint32_t id : card_full_selection_ ? *card_full_selection_ : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (!cat_->merge_ability(u.catalog_id).empty()) out.push_back(id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool MeleeGame::liftoff_busy(std::uint32_t id) const {
    if (!cat_ || OMC_ENV_ONCE("OMC_LIFTOFF_WHILE_TRAINING") || id >= world_.units().size()) return false;
    sim::Fixed frac;
    if (!world_.pending_progress(id, frac)) return false;
    return cat_->ability_disables_class(cat_->liftoff_ability(world_.units()[id].catalog_id), "CAbilQueue");
}

std::uint32_t MeleeGame::selected_liftoff_structure(bool flying) const {
    if (cfg_.human_player < 0 || !cat_) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.flying != flying) continue;
        if (!cat_->liftoff_ability(u.catalog_id).empty()) return id;
    }
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::selected_depot(bool lowered) const {
    if (cfg_.human_player < 0 || !cat_) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        static const bool kTargetOld = std::getenv("OMC_DEPOT_CARD_TARGET_OLD") != nullptr;
        if (kTargetOld ? (u.lowered != lowered || world_.is_depot_morphing(id)) : world_.depot_shown_lowered(u) != lowered) continue;
        if (!cat_->depot_lower_ability(u.catalog_id).empty()) return id;
    }
    return sim::kNoTarget;
}

bool geyser_covered(const sim::World& world, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_GEYSER_DRAWN_UNDER") != nullptr;
    if (kOld || !u.alive || !u.resource_raw || !u.is_gas) return false;
    const sim::Fixed tol = sim::Fixed::from_ratio(1, 2);
    for (const sim::Unit& s : world.units()) {
        if (!s.alive || s.id == u.id || !s.is_gas || s.resource_raw) continue;
        const sim::Fixed dx = s.x > u.x ? s.x - u.x : u.x - s.x, dy = s.y > u.y ? s.y - u.y : u.y - s.y;
        if (dx < tol && dy < tol) return true;
    }
    return false;
}

bool MeleeGame::geyser_covered(const sim::Unit& u) const { return app::geyser_covered(world_, u); }

std::uint32_t MeleeGame::selected_loaded_transport() const {
    if (cfg_.human_player < 0) return sim::kNoTarget;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing) continue;
        if (u.cargo_space > 0 && world_.cargo_used(id) > 0) return id;
    }
    return sim::kNoTarget;
}

int MeleeGame::select_rank(const sim::Unit& u) const {
    if (!cat_ || u.catalog_id.empty()) return 0;
    const auto p = cat_->unit_subgroup_priority(u.catalog_id);
    return p ? *p : 0;
}

std::uint32_t MeleeGame::click_select_at(const Control& ctrl, const ScreenPoint& p) const {
    const std::uint32_t hit = ctrl.click_pick(world_, p);
    if (hit != sim::kNoTarget) return hit;
    if (const std::uint32_t drawn = ctrl.drawn_pick(world_, p); drawn != sim::kNoTarget) return drawn;
    auto hidden = [&](std::uint32_t id) {
        return select_hidden(world_, world_.units()[id], cfg_.human_player);
    };
    std::vector<std::uint32_t> box = ctrl.box_select(world_, ScreenRect{p.x - 6.0f, p.y - 6.0f, p.x + 6.0f, p.y + 6.0f}, false);
    box.erase(std::remove_if(box.begin(), box.end(), [&](std::uint32_t id) { return ctrl.body_has_volumes(id) || hidden(id) || !ctrl.pick_allowed(id); }),
              box.end());
    if (!box.empty()) {
        std::uint32_t best = box[0];
        sim::Fixed wx, wy;
        if (box.size() > 1 && ctrl.ground_point(world_, p, wx, wy)) {
            sim::Fixed best_d2;
            bool first = true;
            for (std::uint32_t id : box) {
                const sim::Unit& u = world_.units()[id];
                const sim::Fixed dx = u.x - wx, dy = u.y - wy, d2 = dx * dx + dy * dy;
                if (first || d2 < best_d2) { best = id; best_d2 = d2; first = false; }
            }
        }
        return best;
    }
    const std::uint32_t enemy = ctrl.pick_target(world_, p);
    if (enemy != sim::kNoTarget && ctrl.pick_allowed(enemy) && !ctrl.body_has_volumes(enemy) && !hidden(enemy)) return enemy;
    return sim::kNoTarget;
}

static bool whole_body(const formats::Model& m, const render::Mat4& world, int seq, float time_ms, std::vector<PickVolume>& out) {
    constexpr float kStandIn = 50.0f, kFlesh = 0.18f;
    PickVolume body;
    render::Mat4 centre = render::Mat4::identity();
    bool stand_in = false;
    for (int i = 0; i < 3; ++i) {
        body.size[i] = 0.5f * (m.bounds_max[i] - m.bounds_min[i]);
        if (!(body.size[i] >= 0.0f)) return false;
        centre.m[std::size_t(12 + i)] = 0.5f * (m.bounds_max[i] + m.bounds_min[i]);
        stand_in = stand_in || body.size[i] > kStandIn;
    }
    if (!stand_in) {
        body.whole = 1e-3f;
        for (int i = 0; i < 3; ++i) {
            const float* axis = &world.m[std::size_t(i * 4)];
            body.whole += body.size[i] * std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
        }
        if (!invert_mat4(world * centre, body.inv)) return false;
        out.push_back(body);
        return true;
    }
    if (seq < 0 || std::size_t(seq) >= m.sequences.size()) return false;
    body.shape = 1;
    body.size[0] = kFlesh;
    const std::size_t had = out.size();
    for (const render::Mat4& bone : render::pose_world(m, std::uint32_t(seq), time_ms)) {
        for (int i = 0; i < 3; ++i) centre.m[std::size_t(12 + i)] = bone.m[std::size_t(12 + i)];
        if (invert_mat4(world * centre, body.inv)) out.push_back(body);
    }
    return out.size() > had;
}

bool MeleeGame::PickVolumesOf::volumes(std::uint32_t id, std::vector<PickVolume>& out) const {
    if (id >= game->scene_.pick_pose.size()) return false;
    const PickPose& p = game->scene_.pick_pose[id];
    if (!p.model || p.frame != game->scene_.pick_frame) return false;
    const formats::Model& m = *p.model;
    static const bool whole_old = std::getenv("OMC_STORY_CURSORABLE_OLD") != nullptr;
    if (!m.has_tight_hit && m.hit_fuzzy.empty()) {
        if (whole_old || !game->mission_view_.story_view) return false;
        return whole_body(m, p.world, p.seq, p.time_ms, out);
    }
    std::vector<render::Mat4> bones;
    if (p.seq >= 0 && std::size_t(p.seq) < m.sequences.size()) bones = render::pose_world(m, std::uint32_t(p.seq), p.time_ms);
    auto add = [&](const formats::M3HitShape& s, bool tight) {
        render::Mat4 local;
        for (int i = 0; i < 16; ++i) local.m[std::size_t(i)] = s.m[i];
        render::Mat4 bone = render::Mat4::identity();
        if (s.bone >= 0 && std::size_t(s.bone) < bones.size()) {
            bone = bones[std::size_t(s.bone)];
        } else if (s.bone >= 0 && m.inverse_bind.size() >= (std::size_t(s.bone) + 1) * 16) {
            render::Mat4 ib;
            for (int i = 0; i < 16; ++i) ib.m[std::size_t(i)] = m.inverse_bind[std::size_t(s.bone) * 16 + std::size_t(i)];
            if (!invert_mat4(ib, bone)) bone = render::Mat4::identity();
        }
        PickVolume v;
        v.shape = s.shape;
        v.tight = tight;
        for (int i = 0; i < 3; ++i) v.size[i] = s.size[i];
        if (!invert_mat4(p.world * bone * local, v.inv)) return;
        out.push_back(v);
    };
    if (m.has_tight_hit) add(m.hit_tight, true);
    for (const formats::M3HitShape& s : m.hit_fuzzy) add(s, false);
    return true;
}

bool MeleeGame::PickVolumesOf::bounds(std::uint32_t id, std::vector<PickVolume>& out) const {
    if (id >= game->scene_.pick_pose.size() || game->mission_view_.story_view) return false;
    const PickPose& p = game->scene_.pick_pose[id];
    if (!p.model || p.frame != game->scene_.pick_frame || p.model->has_tight_hit || !p.model->hit_fuzzy.empty()) return false;
    PickVolume box;
    std::vector<PickVolume> body;
    if (!whole_body(*p.model, p.world, -1, 0.0f, body) || body.empty()) return false;
    box = body.front();
    if (!(box.size[0] > 0.0f && box.size[1] > 0.0f && box.size[2] > 0.0f)) return false;
    box.whole = 0.0f;
    out.push_back(box);
    return true;
}

std::uint32_t MeleeGame::PickVolumesOf::drawn_at(const float* o, const float* d, const std::function<bool(std::uint32_t)>& wanted, float* t) const {
    if (game->mission_view_.story_view) return sim::kNoTarget;
    const MatchScene& scene = game->scene_;
    std::uint32_t best = sim::kNoTarget;
    float limit = 1.0f;
    const auto offer = [&](std::uint32_t id, const PickPose& p) {
        if (id >= scene.pick_pose.size() || scene.pick_pose[id].frame != scene.pick_frame) return;
        if (!p.model || p.frame != scene.pick_frame || p.model == scene.driver.default_model || !wanted(id)) return;
        const float at = drawn_hit({id, p.model, p.world, p.seq, p.time_ms}, o, d, true, limit);
        if (at < 0.0f) return;
        limit = at;
        best = id;
    };
    for (std::uint32_t id = 0; id < scene.pick_pose.size(); ++id) offer(id, scene.pick_pose[id]);
    for (const MatchScene::PickPart& part : scene.pick_parts) offer(part.unit, part.pose);
    if (t) *t = limit;
    return best;
}

bool MeleeGame::PickVolumesOf::may_hit(std::uint32_t id, const float* o, const float* d) const {
    if (!broadphase || id >= game->scene_.pick_pose.size()) return true;
    const PickPose& p = game->scene_.pick_pose[id];
    if (!p.model || p.frame != game->scene_.pick_frame) return true;
    const formats::Model& m = *p.model;
    if (!m.has_tight_hit && m.hit_fuzzy.empty()) return true;
    const int seq = (p.seq >= 0 && std::size_t(p.seq) < m.sequences.size()) ? p.seq : -1;
    auto it = reach.find({model_cache_key(p.model), seq});
    auto col_scale = [](const render::Mat4& t) {
        float s = 0.0f;
        for (int c = 0; c < 3; ++c)
            s = std::max(s, std::sqrt(t.m[std::size_t(c * 4)] * t.m[std::size_t(c * 4)] + t.m[std::size_t(c * 4 + 1)] * t.m[std::size_t(c * 4 + 1)] +
                                      t.m[std::size_t(c * 4 + 2)] * t.m[std::size_t(c * 4 + 2)]));
        return s;
    };
    if (it == reach.end()) {
        float r = 0.0f;
        auto measure = [&](const std::vector<render::Mat4>& bones) {
            auto one = [&](const formats::M3HitShape& s) {
                render::Mat4 local;
                for (int i = 0; i < 16; ++i) local.m[std::size_t(i)] = s.m[i];
                render::Mat4 bone = render::Mat4::identity();
                if (s.bone >= 0 && std::size_t(s.bone) < bones.size()) {
                    bone = bones[std::size_t(s.bone)];
                } else if (s.bone >= 0 && m.inverse_bind.size() >= (std::size_t(s.bone) + 1) * 16) {
                    render::Mat4 ib;
                    for (int i = 0; i < 16; ++i) ib.m[std::size_t(i)] = m.inverse_bind[std::size_t(s.bone) * 16 + std::size_t(i)];
                    if (!invert_mat4(ib, bone)) bone = render::Mat4::identity();
                }
                const render::Mat4 t = bone * local;
                const float lr = s.shape == 0 ? std::sqrt(s.size[0] * s.size[0] + s.size[1] * s.size[1] + s.size[2] * s.size[2])
                                 : s.shape == 1 ? s.size[0] : s.size[0] + 0.5f * std::fabs(s.size[1]);
                const float c = std::sqrt(t.m[12] * t.m[12] + t.m[13] * t.m[13] + t.m[14] * t.m[14]);
                r = std::max(r, c + lr * col_scale(t));
            };
            if (m.has_tight_hit) one(m.hit_tight);
            for (const formats::M3HitShape& s : m.hit_fuzzy) one(s);
        };
        measure({});
        if (seq >= 0) {
            const float len = float(m.sequences[std::size_t(seq)].length_ms());
            for (int k = 0; k <= 16; ++k) measure(render::pose_world(m, std::uint32_t(seq), len * float(k) / 16.0f));
        }
        it = reach.emplace(std::make_pair(model_cache_key(p.model), seq), r * 1.5f + 0.5f).first;
    }
    const float R = it->second * col_scale(p.world);
    const float c[3] = {p.world.m[12], p.world.m[13], p.world.m[14]};
    const float q[3] = {c[0] - o[0], c[1] - o[1], c[2] - o[2]};
    const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    float t = dd > 0.0f ? (q[0] * d[0] + q[1] * d[1] + q[2] * d[2]) / dd : 0.0f;
    if (t < 0.0f) t = 0.0f;
    const float e[3] = {o[0] + d[0] * t - c[0], o[1] + d[1] * t - c[1], o[2] + d[2] * t - c[2]};
    return e[0] * e[0] + e[1] * e[1] + e[2] * e[2] <= R * R;
}

static bool worker_is_idle(const sim::Unit& u, int human_player) {
    return u.alive && u.player == human_player && u.is_worker && u.orders.empty() &&
           u.construct_target == sim::kNoTarget && u.mine_cd.raw() <= 0;
}

std::vector<std::uint32_t> MeleeGame::army_units() const {
    std::vector<std::uint32_t> army;
    if (cfg_.human_player < 0 || !cat_) return army;
    for (const Unit& u : world_.units())
        if (u.alive && u.player == cfg_.human_player && !u.catalog_id.empty() &&
            cat_->unit_flag(u.catalog_id, "ArmySelect"))
            army.push_back(u.id);
    return army;
}

std::vector<std::uint32_t> MeleeGame::ready_warp_gates() const {
    std::vector<std::uint32_t> gates;
    if (cfg_.human_player < 0 || !cat_) return gates;
    static const bool warp_scan_old = std::getenv("OMC_HUD_WARP_SCAN_OLD") != nullptr;
    for (const Unit& u : world_.units()) {
        if (!u.alive || u.constructing || u.player != cfg_.human_player || u.catalog_id.empty()) continue;
        if (warp_scan_old ? cat_->unit_warp_products(u.catalog_id).empty() : !hud_catalog_.unit(*cat_, u.catalog_id).warps_in) continue;
        if (!world_.warp_ready(u.id)) continue;
        gates.push_back(u.id);
    }
    return gates;
}

int MeleeGame::idle_worker_count() const {
    if (cfg_.human_player < 0) return 0;
    int n = 0;
    for (const Unit& u : world_.units())
        if (worker_is_idle(u, cfg_.human_player)) ++n;
    return n;
}

std::vector<std::uint32_t> MeleeGame::idle_workers() const {
    std::vector<std::uint32_t> ids;
    if (cfg_.human_player < 0) return ids;
    for (const Unit& u : world_.units())
        if (worker_is_idle(u, cfg_.human_player)) ids.push_back(u.id);
    return ids;
}

std::uint32_t MeleeGame::select_next_idle_worker() {
    const std::size_t n = world_.units().size();
    const std::size_t start = (selection_.size() == 1 && selection_[0] < n) ? selection_[0] + 1 : 0;
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t id = (start + k) % n;
        if (!worker_is_idle(world_.unit(std::uint32_t(id)), cfg_.human_player)) continue;
        set_selection({std::uint32_t(id)});
        return std::uint32_t(id);
    }
    return sim::kNoTarget;
}

void MeleeGame::wire_box_rules(Control& c) const {
    if (!pointer_.select_rules_672) return;
    Control::BoxRules br;
    br.on = true;
    br.rank = [this](const sim::Unit& u) { return select_rank(u); };
    c.set_box_rules(std::move(br));
}

void MeleeGame::wire_pick_seen(Control& c) const {
    c.set_pick_seen([this](const sim::Unit& u) {
        if (fog_view_.reveal || fog_view_.vision.width() <= 0 || fog_view_.vision.state_at(u.x, u.y) == sim::Visibility::Visible) return true;
        if (!(u.attributes & sim::kAttrStructure)) return false;
        static const bool kUnknownOld = std::getenv("OMC_PICK_UNKNOWN_BUILDING_OLD") != nullptr;
        if (kUnknownOld) return true;
        const auto last = fog_view_.snapshots.find(u.id);
        if (last == fog_view_.snapshots.end()) return !overlay_hover_hidden(u.id);
        return last->second.x == float(u.x.to_double()) && last->second.y == float(u.y.to_double());
    });
}

std::vector<std::uint8_t> MeleeGame::portrait_call(const std::string& pid, int mode) {
    if (!portrait_renderer_ || !models_ || !ui_store_) return {1};
    const MeleeModels::Portrait* p = models_->portrait(*ui_store_, pid);
    if (!p) return {1};
    const std::uint32_t pw = last_portrait_w_ ? last_portrait_w_ : 1, ph = last_portrait_h_ ? last_portrait_h_ : 1;
    std::vector<std::uint8_t> img;
    portrait_load_mode() = mode;
    try { img = portrait_renderer_(*ui_store_, p->model, p->fov_rad, p->cam_bone, p->znear, p->zfar, pw, ph, p->light.found ? &p->light : nullptr); } catch (...) {}
    portrait_load_mode() = 0;
    return img;
}

void MeleeGame::warm_selection_assets(std::uint32_t view_w, std::uint32_t view_h) {
    if (!selection_warm_ || warming_ || cfg_.human_player < 0 || !ui_store_ || !cat_ || replay_drive_) return;
    std::vector<std::uint32_t> picks;
    const bool later = portrait_async_ && warm_started_;
    if (warm_seen_.size() < world_.units().size()) warm_seen_.resize(world_.units().size(), 0);
    for (const Unit& u : world_.units()) {
        if (warm_seen_[u.id]) continue;
        if (u.player < 0) { warm_seen_[u.id] = 1; continue; }
        if (!u.alive || u.in_gas_structure || u.catalog_id.empty()) continue;
        if (u.player != cfg_.human_player) {
            if (!warm_foreign_) continue;
            if (!fog_view_.reveal && fog_view_.vision.width() > 0 &&
                !hud_fog_body_drawn(fog_body_state(u.player, int(fog_view_.vision.state_at(u.x, u.y)), fog_view_.hidden_black), FogVisibility(u.fog_visibility)))
                continue;
        }
        warm_seen_[u.id] = 1;
        if (warmed_types_.count(u.catalog_id)) continue;
        warmed_types_.insert(u.catalog_id);
        if (later) {
            OMC_PROF_SCOPE("ov.warm_request");
            if (!models_ || models_->prefetch_portrait(*ui_store_, u.catalog_id)) portrait_call(u.catalog_id, 2);
            warm_pending_.push_back({u.id, u.catalog_id});
            render::frame_prof_count("warm.requested", 1.0);
        } else {
            picks.push_back(u.id);
        }
    }
    if (!world_.units().empty()) warm_started_ = true;
    if (picks.empty() && later && !warm_pending_.empty()) {
        for (std::size_t k = 0; k < warm_pending_.size() && k < 4; ++k) {
            const PendingWarm pw = warm_pending_[k];
            if (pw.id >= world_.units().size() || !world_.unit(pw.id).alive) {
                warm_pending_.erase(warm_pending_.begin() + std::ptrdiff_t(k));
                break;
            }
            if (models_ && !models_->prefetch_portrait(*ui_store_, pw.type)) continue;
            if (portrait_call(pw.type, 2).size() != 1) break;
            warm_pending_.erase(warm_pending_.begin() + std::ptrdiff_t(k));
            picks.push_back(pw.id);
            break;
        }
        render::frame_prof_count("warm.pending", double(warm_pending_.size()));
    }
    if (picks.empty()) return;
    OMC_PROF_SCOPE("ov.warm");
    render::frame_prof_count("warm.types", double(picks.size()));
    if (portrait_async_ && !later)
        for (std::uint32_t id : picks) portrait_call(world_.unit(id).catalog_id, 2);
    const std::vector<std::uint32_t> saved_sel = selection_;
    const SelectionGroups saved_groups = armed_.groups;
    const std::vector<std::uint32_t> saved_members = armed_.group_members;
    const int saved_page = group_page_;
    const auto saved_hover = pointer_.hover_unit;
    const int saved_trail_tick = status_trail_tick_;
    const std::vector<float> saved_trails[4] = {status_trail_life_, status_trail_shield_, status_rate_life_, status_rate_shield_};
    warming_ = true;
    std::vector<std::uint8_t> scratch;
    try {
        for (std::uint32_t id : picks) {
            selection_ = {id};
            build_overlay(view_w, view_h, scratch);
        }
        if (picks.size() >= 2) {
            selection_ = picks;
            build_overlay(view_w, view_h, scratch);
        }
    } catch (...) {
    }
    warming_ = false;
    selection_ = saved_sel;
    armed_.groups = saved_groups;
    armed_.group_members = saved_members;
    group_page_ = saved_page;
    pointer_.hover_unit = saved_hover;
    status_trail_tick_ = saved_trail_tick;
    status_trail_life_ = saved_trails[0];
    status_trail_shield_ = saved_trails[1];
    status_rate_life_ = saved_trails[2];
    status_rate_shield_ = saved_trails[3];
}

void MeleeGame::allow_story_picks(Control& ctrl) const {
    const char* pick_old = std::getenv("OMC_STORY_PICK_OLD");
    ctrl.set_pick_unselectable(mission_view_.story_view && !(pick_old && *pick_old && *pick_old != '0'));
    if (mission_view_.hooks.cursorable) ctrl.set_pick_allowed(mission_view_.hooks.cursorable);
}

}

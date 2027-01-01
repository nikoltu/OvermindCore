#include "scene_emitter.hpp"

namespace omc::app {

static int construction_sequence(const formats::Model& m, double progress) {
    static const char* kStageLetters[] = {"A", "B", "C", "D", "E", "F"};
    std::vector<const char*> stages;
    for (const char* L : kStageLetters)
        if (render::select_sequence(m, {"Build", L}) >= 0) stages.push_back(L);
    if (stages.empty()) {
        return render::select_sequence(m, {"Morph"});
    }
    double p = progress;
    if (!(p >= 0.0)) p = 0.0;
    if (p > 1.0) p = 1.0;
    std::size_t idx = std::size_t(p * double(stages.size()));
    if (idx >= stages.size()) idx = stages.size() - 1;
    const char* L = stages[idx];
    const int hold = render::select_sequence(m, {"Build", L, "Stand"});
    if (hold >= 0) return hold;
    return render::select_sequence(m, {"Build", L, "Start"});
}

int timed_ladder_stage(const formats::Model& model, const std::vector<std::vector<std::string>>& ladder, double p,
                              double total_ms, int fallback) {
    static const bool kEqualStages = std::getenv("OMC_PROGRESS_EQUAL_STAGES") != nullptr;
    if (kEqualStages || !(total_ms > 0.0) || ladder.empty()) return fallback;
    std::vector<double> len(ladder.size(), -1.0);
    double fixed = 0.0;
    int stands = 0;
    for (std::size_t si = 0; si < ladder.size(); ++si) {
        const std::vector<std::string>& sp = ladder[si];
        static const bool kWarpOld = std::getenv("OMC_WARPIN_PHASES_OLD") != nullptr;
        const bool transition = !kWarpOld && (std::find(sp.begin(), sp.end(), "Start") != sp.end() ||
                                              std::find(sp.begin(), sp.end(), "End") != sp.end());
        const bool stand = !transition && std::find(sp.begin(), sp.end(), "Stand") != sp.end();
        const int sq = stand ? -1 : render::select_sequence(model, sp, 0);
        if (!stand && sq >= 0 && std::size_t(sq) < model.sequences.size()) {
            len[si] = double(model.sequences[std::size_t(sq)].length_ms());
            fixed += len[si];
        } else {
            ++stands;
        }
    }
    if (stands <= 0 || fixed >= total_ms) return fallback;
    const double each = (total_ms - fixed) / double(stands);
    double at = 0.0;
    const double now = p * total_ms;
    for (std::size_t si = 0; si < ladder.size(); ++si) {
        at += len[si] >= 0.0 ? len[si] : each;
        if (now < at) return int(si);
    }
    return int(ladder.size()) - 1;
}

void SceneEmitter::unit_construction(UnitFrame& uf, render::ActorInstance& a) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const formats::Model* m = uf.m;
    const auto& ladder = scene_.construction_ladder(ctx_, u.catalog_id);
    if (u.warp_forming) {
        if (a.construction_stage != 0) {
            a.anim_play("Construction", {"Birth"},  false,  1);
            a.construction_stage = 0;
        }
        inst.seq = a.current_sequence();
        if (inst.seq >= 0 && std::size_t(inst.seq) < m->sequences.size()) {
            double p = u.build_progress.to_double();
            if (!(p >= 0.0)) p = 0.0;
            if (p > 1.0) p = 1.0;
            inst.time_ms = float(p) * float(m->sequences[std::size_t(inst.seq)].length_ms());
        }
        {
            int wseq = -1;
            float wt = 0.0f;
            if (render::warp_build_phase(*m, u.build_progress.to_double(), u.build_time.to_double() * 1000.0, wseq,
                wt)) {
                inst.seq = wseq;
                inst.time_ms = wt;
            }
        }
    } else if (!ladder.empty()) {
        double p = u.build_progress.to_double();
        if (!(p >= 0.0)) p = 0.0;
        if (p > 1.0) p = 1.0;
        int stage = int(p * double(ladder.size()));
        if (stage >= int(ladder.size())) stage = int(ladder.size()) - 1;
        stage = timed_ladder_stage(*m, ladder, p, u.build_time.to_double() * 1000.0, stage);
        if (a.construction_stage != stage) {
            const std::vector<std::string>& props = ladder[std::size_t(stage)];
            const bool transition = std::find(props.begin(), props.end(), "Start") != props.end() ||
                                    std::find(props.begin(), props.end(), "End") != props.end();
            const bool hold = !transition && std::find(props.begin(), props.end(), "Stand") != props.end();
            a.anim_play("Construction", props,  hold,  1);
            a.construction_stage = stage;
        }
        inst.seq = a.current_sequence();
    } else {
        const int cseq = construction_sequence(*m, u.build_progress.to_double());
        if (cseq >= 0) inst.seq = cseq;
    }
}

void SceneEmitter::unit_base_layers(UnitFrame& uf, render::ActorInstance& a) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    static const bool kBaseFillOld = std::getenv("OMC_ANIM_BASE_FILL_OLD") != nullptr;
    static const bool kStandFillOld = std::getenv("OMC_ANIM_STAND_FILL_OLD") != nullptr;
    static const bool kFillSkipOld = std::getenv("OMC_ANIM_FILL_SKIP_OLD") != nullptr;
    const bool base_walks = a.baseline == render::AnimState::Walk || a.baseline == render::AnimState::FlyWalk;
    const render::AnimSlot* top = a.top_slot();
    bool whole_body_top = false;
    if (top && !kFillSkipOld)
        for (const char* k : {"Construction", "Birth", "Work", "Build"})
            if (top->name == k ||
                std::find(top->props.begin(), top->props.end(), k) != top->props.end()) whole_body_top = true;
    if (!kBaseFillOld && top && (base_walks || (!kStandFillOld && !whole_body_top && !a.baseline_stopped && !a.dead))) {
        const int base_seq = a.sequence_of(a.baseline);
        if (base_seq >= 0 && base_seq != inst.seq) inst.global_layers.push_back({std::uint32_t(base_seq), a.clock});
    }
    static const bool kGlobalLayerTrace = std::getenv("OMC_GLOBAL_LAYER_TRACE") != nullptr;
    if (kGlobalLayerTrace && !inst.global_layers.empty()) {
        static int ng = 0;
        if (ng++ < 24)
            std::fprintf(stderr, "[gl] tick %d unit %u %s seq %d t %.0f | layers %zu first seq %u t %.0f\n",
                world_.tick(), unsigned(u.id), u.catalog_id.c_str(),
                         inst.seq, double(inst.time_ms), inst.global_layers.size(),
                             unsigned(inst.global_layers[0].seq), double(inst.global_layers[0].time_ms));
    }
}

void SceneEmitter::unit_animate(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const formats::Model* m = uf.m;
    const std::array<float, 3>& ms = uf.ms;
    if (!m || u.id >= scene_.driver.actors.size()) return;
    render::ActorInstance& a = scene_.driver.actors[u.id];
    inst.world =
        render::translation(uf.wx, uf.wy, uf.wz) * a.orient() * render::scaling(ms[0], ms[1], ms[2]);
    inst.seq = a.current_sequence();
    if (u.constructing) {
        unit_construction(uf, a);
    } else if (a.construction_stage >= 0) {
        a.anim_clear("Construction");
        a.construction_stage = -1;
        inst.seq = a.current_sequence();
    }
    const bool on_the_job = u.construct_target != sim::kNoTarget;
    if (on_the_job && !a.anim_playing("Build")) {
        a.anim_play("Build", {"Work"},  true,  1);
        inst.seq = a.current_sequence();
    } else if (!on_the_job && a.anim_playing("Build")) {
        a.anim_clear("Build");
        inst.seq = a.current_sequence();
    }
    inst.time_ms = a.current_time();
    inst.looped = a.looped() ? 1 : 0;
    static const bool kBodyRateOld = std::getenv("OMC_BODY_CLIP_RATE_OLD") != nullptr;
    if (!kBodyRateOld) inst.clip_rate = a.current_rate();
    inst.global_layers = a.global_layers();
    unit_base_layers(uf, a);
}

void SceneEmitter::unit_selection(UnitFrame& uf) {
    const Unit& u = uf.u;
    for (uint32_t s : selection_)
        if (s == u.id) { uf.selected = true; break; }
    if (uf.selected && armed_.groups.active < armed_.groups.subgroups.size())
        for (uint32_t s : armed_.groups.subgroups[armed_.groups.active].units)
            if (s == u.id) { uf.in_active_subgroup = true; break; }
}

void SceneEmitter::unit_blend(UnitFrame& uf, render::ActorInstance& ba) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    if (!ba.blend_time_set) {
        ba.blend_time_set = true;
        if (cat_)
            if (const auto bt = cat_->unit_anim_blend_time(u.catalog_id)) ba.blend_time_ms = *bt * 1000.0f;
    }
    ba.note_pose(inst.seq, inst.time_ms, &inst.global_layers);
    inst.blend_seq = ba.prev_seq;
    inst.blend_time_ms = ba.prev_time_ms;
    inst.blend_weight = ba.blend_weight();
    if (inst.blend_weight > 0.0f) inst.blend_layers = ba.prev_layers;
    inst.blend2_weight = ba.blend2_weight();
    if (inst.blend2_weight > 0.0f) {
        inst.blend2_seq = ba.prev2_seq;
        inst.blend2_time_ms = ba.prev2_time_ms;
        inst.blend2_layers = ba.prev2_layers;
    }
}

void SceneEmitter::bind_turret(UnitFrame& uf, render::ActorInstance& ba) {
    const Unit& u = uf.u;
    const formats::Model* m = uf.m;
    ba.turret_bound = true;
    if (cat_ && !u.catalog_id.empty() && !u.wpn_id.empty()) {
        const std::string tid = cat_->weapon_turret(u.catalog_id, u.wpn_id);
        if (const auto ts = tid.empty() ? std::nullopt : cat_->turret(tid)) {
            const int att = render::attachment_index(*m, "TurretZ");
            if (att >= 0 && std::size_t(att) < m->attachments.size()) {
                ba.turret_bone = int(m->attachments[std::size_t(att)].bone);
                const float d2r = 3.1415927f / 180.0f;
                ba.turret_rate_rad = float(ts->yaw_rate) * d2r;
                ba.turret_arc_rad = float(ts->yaw_arc) * d2r;
                ba.turret_start_rad = float(ts->yaw_start) * d2r;
                ba.turret_idle_rate_rad = float(ts->yaw_idle_rate) * d2r;
                ba.turret_spin = ts->idle == "Spin";
                ba.turret_hold = ts->idle == "Hold" && !std::getenv("OMC_TURRET_HOLD_RESETS");
                if (!std::getenv("OMC_NO_TURRET_FIDGET")) {
                    ba.turret_fidget_min_s = float(ts->fidget_delay_min);
                    ba.turret_fidget_max_s = float(ts->fidget_delay_max);
                    ba.turret_fidget_turn_rad = float(ts->fidget_turn_angle) * d2r;
                    ba.turret_fidget_rate_rad = float(ts->fidget_turning_rate) * d2r;
                    ba.turret_fidget_chance = float(ts->fidget_turn_chance);
                }
                ba.turret_yaw = ba.turret_start_rad;
            }
        }
    }
}

void SceneEmitter::aim_turret(UnitFrame& uf, render::ActorInstance& ba) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    ba.turret_has_goal = false;
    if (u.target < world_.units().size() && world_.units()[u.target].alive) {
        const Unit& t = world_.units()[u.target];
        const float tx = float(t.x.to_double()) - uf.wx, ty = float(t.y.to_double()) - uf.wy;
        if (tx != 0.0f || ty != 0.0f) {
            ba.turret_goal = std::atan2(ty, tx) - ba.facing;
            ba.turret_has_goal = true;
        }
    }
    inst.turret_bone = ba.turret_bone;
    inst.turret_yaw = ba.turret_yaw;
}

static void into_model(const render::Mat4& world, const float at[3], float out[3]) {
    const float dw[3] = {at[0] - world.m[12], at[1] - world.m[13], at[2] - world.m[14]};
    for (int c = 0; c < 3; ++c) {
        const float* col = &world.m[std::size_t(c) * 4];
        const float l2 = col[0] * col[0] + col[1] * col[1] + col[2] * col[2];
        out[c] = l2 > 1e-12f ? (col[0] * dw[0] + col[1] * dw[1] + col[2] * dw[2]) / l2 : 0.0f;
    }
}

bool SceneEmitter::look_place(const campaign::LookTarget& target, float out[3]) const {
    if (target.kind == campaign::LookKind::Place) return true;
    if (target.kind == campaign::LookKind::Unit) {
        const std::uint64_t id = std::uint64_t(target.id - 1);
        if (target.id <= 0 || id >= world_.units().size() || !world_.units()[id].alive) return false;
        scene_.unit_attach_world(ctx_, camera_, world_.units()[id], "Ref_Center", nullptr, out, true);
        return true;
    }
    if (target.id <= 0 || std::uint64_t(target.id) > script_actors_.points.size()) return false;
    const std::uint64_t host = script_actors_.points[std::size_t(target.id - 1)].host;
    for (const EffectActor& a : scene_.fx_host.actors()) {
        if (!a.script || a.script_key != host) continue;
        out[0] = a.x;
        out[1] = a.y;
        out[2] = a.z;
        return true;
    }
    return false;
}

void SceneEmitter::script_looks(UnitFrame& uf) {
    const auto place = [this](const campaign::LookTarget& t, float out[3]) { return look_place(t, out); };
    const auto folded = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const double tick = mission_view_.hooks.room_tick + double(alpha);
    for (const campaign::ActorLook& l : mission_view_.hooks.room.looks) {
        if (l.unit != std::int64_t(uf.u.id) + 1) continue;
        const float level = float(l.level(tick));
        float at[3], dm[3];
        if (level <= 0.0f || !campaign::look_point(l, tick, place, at)) continue;
        into_model(uf.inst.world, at, dm);
        for (std::size_t g = 0; g < uf.m->turret_groups.size(); ++g) {
            if (folded(uf.m->turret_groups[g].name) != folded(l.group)) continue;
            render::LookAim la;
            la.group = int(g);
            la.weight = level;
            for (int c = 0; c < 3; ++c) la.target[c] = dm[c];
            render::LookAims& all = uf.inst.look;
            all.erase(std::remove_if(all.begin(), all.end(), [&la](const render::LookAim& o) { return o.group == la.group; }), all.end());
            all.push_back(la);
            break;
        }
    }
}

void SceneEmitter::aim_looks(UnitFrame& uf, render::ActorInstance& ba) {
    render::SceneInstance& inst = uf.inst;
    const formats::Model* m = uf.m;
    float tw[3] = {0.0f, 0.0f, 0.0f};
    bool have = false;
    if (ba.look_target_unit < world_.units().size() && world_.units()[ba.look_target_unit].alive) {
        scene_.unit_attach_world(ctx_, camera_, world_.units()[ba.look_target_unit], "Ref_Center",
            nullptr, tw);
        for (int c = 0; c < 3; ++c) ba.look_point[c] = tw[c];
        ba.look_has_point = true;
    }
    if (ba.look_has_point) {
        for (int c = 0; c < 3; ++c) tw[c] = ba.look_point[c];
        have = true;
    }
    if (have) {
        float dm[3];
        into_model(inst.world, tw, dm);
        for (const render::LookAtState& ls : ba.lookats) {
            if (ls.level <= 0.0f) continue;
            int gi = -1;
            for (std::size_t g = 0; g < m->turret_groups.size(); ++g)
                if (m->turret_groups[g].name == ls.def.group) { gi = int(g); break; }
            if (gi < 0) continue;
            render::LookAim la;
            la.group = gi;
            la.weight = ls.level;
            for (int c = 0; c < 3; ++c) la.target[c] = dm[c];
            inst.look.push_back(la);
        }
    }
}

void SceneEmitter::bind_reach(UnitFrame& uf, render::ActorInstance& ba) {
    const Unit& u = uf.u;
    const formats::Model* m = uf.m;
    ba.reach_bound = true;
    if (!cat_ || u.wpn_id.empty()) return;
    bool ret = false;
    for (const core::XmlNode& n : cat_->resolved("CEffect", cat_->weapon_effect_id(u.wpn_id)))
        if (n.name == "Flags" && n.attr_or("index", "") == "Return" && n.attr_or("value", "0") == "1") ret = true;
    const int tz = ret ? render::attachment_index(*m, "TurretZ") : -1;
    const int wa = ret ? render::attachment_index(*m, "Weapon") : -1;
    if (tz < 0 || std::size_t(tz) >= m->attachments.size()) return;
    const int root = int(m->attachments[std::size_t(tz)].bone);
    auto is_point = [&](int b) {
        const std::string& nm = m->bones[std::size_t(b)].name;
        return nm.rfind("Ref_", 0) == 0 || nm.rfind("Dummy", 0) == 0 || nm == "Attacher";
    };
    std::function<int(int)> depth = [&](int b) {
        int best = 0;
        for (std::size_t c = 0; c < m->bones.size(); ++c)
            if (m->bones[c].parent == b && !is_point(int(c))) best = std::max(best, 1 + depth(int(c)));
        return best;
    };
    int tip = root;
    for (int guard = 0; guard < int(m->bones.size()); ++guard) {
        int next = -1, nd = -1;
        for (std::size_t c = 0; c < m->bones.size(); ++c)
            if (m->bones[c].parent == tip && !is_point(int(c))) {
                const int d = depth(int(c));
                if (d > nd) { nd = d; next = int(c); }
            }
        if (next < 0) break;
        tip = next;
    }
    if (tip != root) {
        ba.reach_root = root;
        ba.reach_tip = tip;
        const std::string lm = cat_->weapon_effect_id(u.wpn_id);
        ba.retract_delay = float(std::atof(cat_->scalar("CEffect", lm, "ReturnDelay").value_or("0").c_str()));
        const auto rm = cat_->effect_missile_movers(lm, "ReturnMovers");
        for (const auto& mv : rm) {
            if (ba.ret_n >= 2) break;
            ba.ret_lte[ba.ret_n] = float(mv.range_lte);
            ba.ret_v0[ba.ret_n] = float(mv.speed);
            ba.ret_acc[ba.ret_n] = float(mv.accel);
            ba.ret_vmax[ba.ret_n] = float(mv.max_speed);
            ++ba.ret_n;
        }
        if (wa >= 0 &&
            std::size_t(wa) < m->attachments.size()) ba.reach_weapon = int(m->attachments[std::size_t(wa)].bone);
    }
}

void SceneEmitter::begin_retract(UnitFrame& uf, render::ActorInstance& ba, float gt) {
    static const bool no_return = std::getenv("OMC_NO_TENTACLE_RETURN") != nullptr;
    ba.reach_live = false;
    static const bool kTurnAtHead = std::getenv("OMC_REACH_TURN_AT_HEAD") != nullptr;
    if (!kTurnAtHead && ba.reach_has_target && ba.reach_target_id < world_.units().size()) {
        const sim::Unit& tu = world_.unit(ba.reach_target_id);
        ba.reach_last_x = float(tu.x.to_double());
        ba.reach_last_y = float(tu.y.to_double());
    }
    ba.reach_has_target = false;
    if (!no_return) {
        ba.retract_t0 = gt;
        ba.retract_from_x = ba.reach_last_x;
        ba.retract_from_y = ba.reach_last_y;
        ba.retract_dist = std::hypot(ba.reach_last_x - uf.wx, ba.reach_last_y - uf.wy);
        int pick = ba.ret_n - 1;
        for (int k = 0; k < ba.ret_n; ++k)
            if (ba.ret_lte[k] <= 0.0f || ba.retract_dist <= ba.ret_lte[k]) { pick = k; break; }
        ba.retract_v0 = pick >= 0 ? ba.ret_v0[pick] : 0.0f;
        ba.retract_acc = pick >= 0 ? ba.ret_acc[pick] : 0.0f;
        ba.retract_vmax = pick >= 0 ? ba.ret_vmax[pick] : 0.0f;
        if (ba.retract_v0 <= 0.0f && ba.retract_acc <= 0.0f && ba.retract_vmax <= 0.0f) ba.retract_t0 = -1.0f;
    }
}

bool SceneEmitter::retract_reach(UnitFrame& uf, render::ActorInstance& ba, float gt, float& hx, float& hy) {
    const float t = gt - ba.retract_t0 - ba.retract_delay;
    float d = 0.0f;
    if (t > 0.0f) {
        const float v0 = ba.retract_v0, a = ba.retract_acc, vm = ba.retract_vmax > 0.0f ? ba.retract_vmax : 1e9f;
        if (a > 0.0f && v0 < vm) {
            const float t1 = (vm - v0) / a;
            d = t < t1 ? v0 * t + 0.5f * a * t * t : v0 * t1 + 0.5f * a * t1 * t1 + vm * (t - t1);
        } else {
            d = std::min(v0 > 0.0f ? v0 : vm, vm) * t;
        }
    }
    if (std::getenv("OMC_REACH_TRACE"))
        std::fprintf(stderr, "[reach] tick %.2f t %.3f d %.2f of %.2f (v0 %.2f a %.2f vmax %.2f delay %.3f)\n",
            double(gt * float(sim::World::kTicksPerSecond)),
                     double(t), double(d), double(ba.retract_dist), double(ba.retract_v0), double(ba.retract_acc),
                         double(ba.retract_vmax),
                     double(ba.retract_delay));
    if (d >= ba.retract_dist) {
        ba.retract_t0 = -1.0f;
    } else {
        const float f = ba.retract_dist > 1e-4f ? d / ba.retract_dist : 1.0f;
        hx = ba.retract_from_x + (uf.wx - ba.retract_from_x) * f;
        hy = ba.retract_from_y + (uf.wy - ba.retract_from_y) * f;
        return true;
    }
    return false;
}

void SceneEmitter::move_reach(UnitFrame& uf, render::ActorInstance& ba) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    bool live = false;
    float hx = 0.0f, hy = 0.0f;
    std::uint32_t tid = 0;
    for (const sim::World::ShotView& v : world_.shots_in_flight())
        if (v.attacker == u.id) {
            hx = float(v.x.to_double());
            hy = float(v.y.to_double());
            tid = v.target;
            live = true;
            break;
        }
    const float gt = (float(world_.tick()) + alpha) / float(sim::World::kTicksPerSecond);
    if (live) {
        ba.reach_live = true;
        ba.reach_last_x = hx;
        ba.reach_last_y = hy;
        ba.reach_target_id = tid;
        ba.reach_has_target = true;
        ba.retract_t0 = -1.0f;
    } else if (ba.reach_live) {
        begin_retract(uf, ba, gt);
    }
    if (!live && ba.retract_t0 >= 0.0f) live = retract_reach(uf, ba, gt, hx, hy);
    if (live) {
        inst.reach_tip_bone = ba.reach_tip;
        inst.reach_root_bone = ba.reach_root;
        inst.reach_weapon_bone = ba.reach_weapon;
        inst.reach_target = {hx, hy, ground_z_at(hx, hy) + 0.3f};
    }
}

void SceneEmitter::unit_rig(UnitFrame& uf) {
    const Unit& u = uf.u;
    const formats::Model* m = uf.m;
    if (!m || u.id >= scene_.driver.actors.size()) return;
    render::ActorInstance& ba = scene_.driver.actors[u.id];
    unit_blend(uf, ba);
    if (!ba.turret_bound) bind_turret(uf, ba);
    if (ba.turret_bone >= 0) aim_turret(uf, ba);
    static const bool kLookAtOld = std::getenv("OMC_LOOKAT_OLD") != nullptr;
    if (!kLookAtOld && !ba.lookats.empty() && !m->turret_groups.empty()) aim_looks(uf, ba);
    if (!mission_view_.hooks.room.looks.empty() && !m->turret_groups.empty()) script_looks(uf);
    static const bool no_reach = std::getenv("OMC_NO_TENTACLE_REACH") != nullptr;
    if (!no_reach && !ba.reach_bound) bind_reach(uf, ba);
    if (!no_reach && ba.reach_tip >= 0) move_reach(uf, ba);
}

}

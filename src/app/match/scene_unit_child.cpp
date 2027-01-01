#include "omc/app/plain_child.hpp"
#include "scene_emitter.hpp"

namespace omc::app {

static void trace_child(const Unit& u, const render::ActorChild& ch, const formats::Model* sm) {
    static std::set<std::string> told;
    if (told.insert(ch.name).second) {
        std::fprintf(stderr, "[child] %s of %s: model %s (verts %u particles %zu seqs %zu)\n", ch.name.c_str(),
            u.catalog_id.c_str(), sm ? "yes" : "NO",
                     sm ? sm->vertex_count : 0u, sm ? sm->particles.size() : std::size_t(0), sm
                         ? sm->sequences.size() : std::size_t(0));
        for (const render::ActorEventRule& r : ch.rules) {
            std::fprintf(stderr, "[child]   %s.%s -> %s", r.head.c_str(), r.sub.c_str(), r.verb.c_str());
            for (const std::string& a : r.args) std::fprintf(stderr, " %s", a.c_str());
            std::fprintf(stderr, "\n");
        }
        if (sm)
            for (const auto& sq : sm->sequences) std::fprintf(stderr, "[child]   seq '%s' %u ms flags %u\n",
                sq.name.c_str(), unsigned(sq.length_ms()), unsigned(sq.flags));
    }
}

void SceneEmitter::start_child_clip(UnitFrame& uf, render::ActorChild& ch, const formats::Model* sm) {
    const Unit& u = uf.u;
    static const bool kEffectChild = std::getenv("OMC_NO_EFFECT_CHILD") == nullptr;
    if (kEffectChild && ch.ladder.empty() && !u.constructing)
        for (const render::ActorEventRule& r : ch.rules)
            if (r.head == "ActorCreation" && r.verb == "AnimPlay" && r.args.size() >= 2) {
                std::vector<std::string> props;
                for (std::size_t k = 1; k < r.args.size(); ++k) {
                    std::size_t s0 = 0;
                    const std::string& a = r.args[k];
                    while (s0 <= a.size()) {
                        const std::size_t e = a.find(',', s0);
                        const std::string tok = a.substr(s0, e == std::string::npos ? std::string::npos : e - s0);
                        if (!tok.empty()) props.push_back(tok);
                        if (e == std::string::npos) break;
                        s0 = e + 1;
                    }
                }
                const bool forever = std::find(props.begin(), props.end(), "PlayForever") != props.end();
                if (forever) props.erase(std::remove(props.begin(), props.end(), "PlayForever"), props.end());
                ch.rig->anim_play(r.args[0], props, forever, 2);
                const int eseq = ch.rig->current_sequence();
                ch.finish_len_ms = forever ? 1e30f : (eseq >= 0 &&
                    std::size_t(eseq) < sm->sequences.size())
                        ? float(sm->sequences[std::size_t(eseq)].length_ms()) : 0.0f;
                ch.finishing = true;
                break;
            }
}

static bool site_ops_old() {
    static const bool old = std::getenv("OMC_SITE_OPS_OLD") != nullptr;
    return old;
}

static std::shared_ptr<const data::SiteOps> child_site_ops(const data::Catalog& cat, const std::string& actor) {
    if (site_ops_old()) return nullptr;
    data::SiteOps ops = data::read_site_ops(cat, "CActorModel", actor);
    return ops.attach() ? std::make_shared<const data::SiteOps>(std::move(ops)) : nullptr;
}

void SceneEmitter::start_child_addition(UnitFrame& uf, render::ActorChild& ch) {
    const Unit& u = uf.u;
    static const bool kAdditionOld = std::getenv("OMC_MODEL_ADDITION_OLD") != nullptr;
    if (kAdditionOld || ch.finishing || !ch.ladder.empty() || u.constructing) return;
    if (const auto ops = child_site_ops(*cat_, ch.name)) {
        ch.site_run->ops = ops;
    } else if (const auto ha = site_ops_old() ? cat_->actor_host_attach(ch.name) : std::nullopt) {
        ch.site = ha->site;
        for (int k = 0; k < 3; ++k) ch.offset[k] = ha->offset[k];
    } else {
        return;
    }
    start_host_owned(ch);
}

void SceneEmitter::start_host_owned(render::ActorChild& ch) {
    ch.addition = true;
    ch.rig->host_owned = true;
    ch.rig->event_rules = ch.rules;
    ch.rig->raise("ActorCreation");
    ch.rig->pump(0.0f);
    for (const auto& pm : ch.pending) ch.rig->send(pm.first, pm.second);
    ch.pending.clear();
}

void SceneEmitter::start_plain_child(UnitFrame& uf, render::ActorChild& ch) {
    if (site_ops_old() || ch.addition || uf.u.constructing || !ch.ladder.empty()) return;
    auto ops = plain_child_ops(*cat_, ch.name, ch.rules, ch.finishing);
    if (!ops) return;
    ch.site_run->ops = std::move(ops);
    if (ch.finishing) {
        ch.sited = true;
        return;
    }
    start_host_owned(ch);
}

void SceneEmitter::start_child_bracket(UnitFrame& uf, render::ActorChild& ch, const formats::Model* sm) {
    const Unit& u = uf.u;
    static const bool kEffectChild = std::getenv("OMC_NO_EFFECT_CHILD") == nullptr;
    static const bool kChildBracketOld = std::getenv("OMC_CHILD_BRACKET_OLD") != nullptr;
    if (kEffectChild && !kChildBracketOld && !ch.addition && !ch.finishing && ch.ladder.empty() && !u.constructing)
        for (const render::ActorEventRule& r : ch.rules) {
            if (r.head != "ActorCreation" || r.verb != "AnimBracketStart" || r.args.size() < 3) continue;
            auto props_of = [](const std::string& a) {
                std::vector<std::string> out;
                std::size_t s0 = 0;
                while (s0 <= a.size()) {
                    const std::size_t e = a.find(',', s0);
                    const std::string tok = a.substr(s0, e == std::string::npos ? std::string::npos : e - s0);
                    if (!tok.empty() && tok != "{}") out.push_back(tok);
                    if (e == std::string::npos) break;
                    s0 = e + 1;
                }
                return out;
            };
            const std::vector<std::string> opening = props_of(r.args[1]);
            const std::vector<std::string> content = props_of(r.args[2]);
            const bool has_open = !opening.empty() && render::select_sequence(*sm, opening, ch.rig->seed) >= 0;
            float once_len = 0.0f;
            if (has_open) {
                ch.rig->anim_play(r.args[0], opening, false, 2);
                for (render::AnimSlot& sl : ch.rig->slots)
                    if (sl.name == r.args[0]) sl.content = content;
            } else if (!content.empty()) {
                static const bool kChildOnceOld = std::getenv("OMC_CHILD_CONTENT_ONCE_OLD") != nullptr;
                bool once = false;
                for (std::size_t q = 3; q < r.args.size() && !kChildOnceOld; ++q)
                    if (r.args[q].find("ContentPlayOnce") != std::string::npos) once = true;
                ch.rig->anim_play(r.args[0], content, !once, 2);
                const int oseq = ch.rig->current_sequence();
                if (once && oseq >= 0 &&
                    std::size_t(oseq) < sm->sequences.size()) once_len = float(sm->sequences[std::size_t(oseq)].length_ms());
            } else {
                continue;
            }
            ch.finish_len_ms = once_len > 0.0f ? once_len : 1e30f;
            ch.finishing = true;
            break;
        }
}

bool SceneEmitter::start_child(UnitFrame& uf, render::ActorChild& ch) {
    const Unit& u = uf.u;
    float sc3[3] = {1.0f, 1.0f, 1.0f};
    const formats::Model* sm = models_->scaffold_model(*ui_store_, ch.name, sc3);
    static const bool kChildTrace = std::getenv("OMC_CHILD_TRACE") != nullptr;
    if (kChildTrace) trace_child(u, ch, sm);
    if (!sm) return false;
    ch.rig = std::make_shared<render::ActorInstance>();
    ch.rig->model = sm;
    ch.rig->seed = u.id + 7;
    ch.rig->has_oneshot = false;
    for (int k = 0; k < 3; ++k) ch.scale[k] = sc3[k];
    static const bool kInheritOld = std::getenv("OMC_HOST_INHERIT_OLD") != nullptr;
    ch.site_run = std::make_shared<render::SiteRun>();
    if (!kInheritOld) ch.site_run->tie.inherits = data::read_inherits(*cat_, "CActorModel", ch.name);
    if (auto f = cat_->actor_host_forward(ch.name)) ch.yaw = std::atan2(f->second, f->first);
    static const bool kChildQuarter = std::getenv("OMC_CHILD_YAW_NO_QUARTER") == nullptr;
    if (kChildQuarter && cat_->actor_host_forward(ch.name)) ch.yaw += 1.5707963f;
    static const bool kChildHostScale = std::getenv("OMC_CHILD_HOST_SCALE") != nullptr;
    if (kChildHostScale && sc3[0] == 1.0f && sc3[1] == 1.0f && sc3[2] == 1.0f) {
        const std::array<float, 3> hs = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_, u.catalog_id));
        for (int k = 0; k < 3; ++k) ch.scale[k] = hs[std::size_t(k)];
    }
    for (const render::ActorEventRule& r : ch.rules)
        if (r.head == "ActorCreation" && r.verb == "Create" && !r.args.empty()) {
            auto ladder = cat_->actor_progress_stages(r.args[0]);
            if (!ladder.empty()) ch.ladder = std::move(ladder);
        }
    start_child_clip(uf, ch, sm);
    start_child_addition(uf, ch);
    start_child_bracket(uf, ch, sm);
    start_plain_child(uf, ch);
    return true;
}

render::Mat4 SceneEmitter::site_child(UnitFrame& uf, render::ActorChild& ch, float scale) {
    const render::SceneInstance& inst = uf.inst;
    if (site_ops_old()) {
        render::Mat4 att = render::translation(0.0f, 0.0f, 0.0f);
        if (inst.model &&
            inst.seq >= 0) render::attachment_transform(*inst.model, ch.site, std::uint32_t(inst.seq), inst.time_ms, att);
        return inst.world * att * render::translation(ch.offset[0], ch.offset[1], ch.offset[2]) *
               render::scaling(ch.scale[0] * scale, ch.scale[1] * scale, ch.scale[2] * scale);
    }
    if (!ch.site_run) ch.site_run = std::make_shared<render::SiteRun>();
    if (!ch.site_run->ops) {
        ch.site_run->ops = std::make_shared<const data::SiteOps>(data::attach_site(ch.site));
    }
    render::SiteWorld site;
    site_clock(site);
    site.host.model = inst.model;
    site.host.face = uf.u.id + 1;
    site.host.seq = inst.seq;
    site.host.time_ms = inst.time_ms;
    site.host.turret_bone = inst.turret_bone;
    site.host.turret_yaw = inst.turret_yaw;
    site.host.layers = &inst.global_layers;
    site.host.look = &inst.look;
    site.at = inst.world;
    site.seed = ch.rig->seed;
    for (std::size_t k = 0; k < 3; ++k) site.caster_at[k] = site.target_at[k] = inst.world.m[12 + k];
    const render::SiteFrame& at = ch.site_run->run(site);
    static const bool kHostedScaleOld = std::getenv("OMC_HOSTED_SCALE_OLD") != nullptr;
    const bool alone = ch.own_scale && !kHostedScaleOld;
    float own[3];
    for (int k = 0; k < 3; ++k) own[k] = (alone ? 1.0f : at.scale[k]) * ch.scale[k] * scale;
    return at.world(own);
}

static bool child_look(const UnitFrame& uf, const render::ActorChild& ch, render::SceneInstance& c) {
    if (!ch.site_run) return true;
    render::LookTie& tie = ch.site_run->tie;
    if (tie.wants_host())
        tie.take({!uf.fx_hidden, uf.inst.opacity, uf.inst.tint, uf.inst.team, uf.inst.team_emissive});
    return tie.apply(c);
}

static std::uint64_t child_source(const Unit& u, const render::ActorChild& ch) {
    return render::source_id(render::SourceKind::Child, u.id, render::source_part(ch.name), render::source_part(ch.site));
}

void MatchScene::note_part(std::uint32_t unit, const render::SceneInstance& inst) {
    if (inst.model && inst.model->vertex_count && inst.opacity > 0.0f)
        pick_parts.push_back({unit, PickPose{inst.model, inst.world, inst.seq, inst.time_ms, pick_frame, inst.tint, inst.opacity}});
}

bool SceneEmitter::emit_child_addition(UnitFrame& uf, render::ActorChild& ch) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    render::ActorInstance& rig = *ch.rig;
    if (!u.alive) {
        return false;
    }
    if (ch.ending && std::none_of(rig.slots.begin(), rig.slots.end(), [&](const auto& s) {
            return s.name == "BSD" && rig.model && s.sequence >= 0 && std::size_t(s.sequence) < rig.model->sequences.size() &&
                s.time_ms + 0.5f < float(rig.model->sequences[std::size_t(s.sequence)].length_ms());
        })) return false;
    render::SceneInstance c;
    c.model = rig.model;
    c.source_id = child_source(uf.u, ch);
    static const bool kAttachScaleOld = std::getenv("OMC_SCRIPT_ATTACH_SCALE_OLD") != nullptr;
    const bool script_state = !kAttachScaleOld && !script_actors_.attach_keys.empty() &&
        script_actors_.attach_keys.count({u.id, ch.name}) != 0;
    const float rig_k = (script_state && rig.bus_scale_set) ? rig.bus_scale : 1.0f;
    if ((script_state || ch.look_sent) && ((rig.bus_visible_set && !rig.bus_visible) || (rig.bus_opacity_set &&
        rig.bus_opacity <= 0.0f))) {
        ++script_actors_.attach_hidden;
        return true;
    }
    if (rig_k != 1.0f) ++script_actors_.attach_scaled;
    c.world = site_child(uf, ch, rig_k);
    c.seq = rig.current_sequence();
    c.time_ms = rig.current_time();
    c.looped = rig.looped() ? 1 : 0;
    c.team = inst.team;
    c.team_emissive = inst.team_emissive;
    if (ch.look_sent && rig.bus_opacity_set) c.opacity = rig.bus_opacity;
    static const bool kAdditionEndOld = std::getenv("OMC_ADDITION_END_OLD") != nullptr;
    if (!kAdditionEndOld && rig.model) {
        const int dq = rig.current_sequence();
        if (dq >= 0 && std::size_t(dq) < rig.model->sequences.size() &&
            rig.model->sequences[std::size_t(dq)].name.compare(0, 5, "Death") == 0 &&
            rig.current_time() + 0.5f >= float(rig.model->sequences[std::size_t(dq)].length_ms())) {
            return false;
        }
    }
    if (!child_look(uf, ch, c)) return true;
    scene_.note_part(uf.u.id, c);
    scene.push_back(c);
    return true;
}

bool SceneEmitter::advance_child(UnitFrame& uf, render::ActorChild& ch) {
    const Unit& u = uf.u;
    render::ActorInstance& rig = *ch.rig;
    if (u.constructing && u.alive) {
        if (!ch.ladder.empty()) {
            double p = u.build_progress.to_double();
            if (!(p >= 0.0)) p = 0.0;
            if (p > 1.0) p = 1.0;
            int stage = int(p * double(ch.ladder.size()));
            if (stage >= int(ch.ladder.size())) stage = int(ch.ladder.size()) - 1;
            if (rig.model) stage = timed_ladder_stage(*rig.model, ch.ladder, p, u.build_time.to_double() * 1000.0,
                stage);
            if (ch.construction_stage != stage) {
                const std::vector<std::string>& props = ch.ladder[std::size_t(stage)];
                const bool transition = std::find(props.begin(), props.end(), "Start") != props.end() ||
                                        std::find(props.begin(), props.end(), "End") != props.end();
                const bool hold = !transition && std::find(props.begin(), props.end(), "Stand") != props.end();
                rig.anim_play("Construction", props,  hold,  1);
                ch.construction_stage = stage;
            }
        }
    } else if (!ch.finishing) {
        const render::ActorEventRule* fin = nullptr;
        for (const render::ActorEventRule& r : ch.rules)
            if (r.head == "UnitConstruction" && r.sub == "Finish" && r.verb == "AnimPlay" &&
                r.args.size() >= 2) fin = &r;
        if (!fin || !u.alive) {
            return false;
        }
        rig.anim_clear("Construction");
        std::vector<std::string> fprops;
        for (std::size_t k = 1; k < fin->args.size(); ++k) {
            std::size_t s0 = 0;
            const std::string& a = fin->args[k];
            while (s0 <= a.size()) {
                const std::size_t e = a.find(',', s0);
                const std::string tok = a.substr(s0, e == std::string::npos ? std::string::npos : e - s0);
                if (!tok.empty()) fprops.push_back(tok);
                if (e == std::string::npos) break;
                s0 = e + 1;
            }
        }
        rig.anim_play(fin->args[0], fprops, false, 2);
        const int fseq = rig.current_sequence();
        ch.finish_len_ms = (fseq >= 0 && std::size_t(fseq) < rig.model->sequences.size())
                               ? float(rig.model->sequences[std::size_t(fseq)].length_ms()) : 0.0f;
        ch.finishing = true;
    } else if (rig.current_time() + 0.5f >= ch.finish_len_ms) {
        static const bool kLiveOutOld = std::getenv("OMC_PARTICLE_LIVE_OUT_OLD") != nullptr;
        if (!kLiveOutOld && rig.model && !rig.model->particles.empty()) {
            float life_s = 0.0f;
            for (const formats::M3Particle& pe : rig.model->particles)
                life_s = std::max(life_s, std::max(pe.lifetime, pe.rand_life2 ? pe.lifetime2 : 0.0f));
            if (life_s > 0.0f) {
                MatchScene::SpentFx sf;
                sf.inst.model = rig.model;
                sf.inst.source_id = child_source(u, ch);
                sf.inst.world = render::translation(uf.wx, uf.wy,
                    uf.wz) * render::rotation_z(ch.yaw) * render::scaling(ch.scale[0], ch.scale[1], ch.scale[2]);
                sf.inst.seq = rig.current_sequence();
                sf.inst.time_ms = rig.current_time();
                sf.inst.emit_end_ms = sf.inst.time_ms;
                sf.inst.team = {0.0f, 0.0f, 0.0f, -1.0f};
                sf.start_ms = scene_.cloak_clock_ms;
                sf.life_ms = life_s * 1000.0f;
                scene_.spent_fx.push_back(sf);
            }
        }
        return false;
    }
    return true;
}

void SceneEmitter::emit_child(UnitFrame& uf, render::ActorChild& ch) {
    render::SceneInstance& inst = uf.inst;
    render::ActorInstance& rig = *ch.rig;
    render::SceneInstance c;
    c.model = rig.model;
    c.source_id = child_source(uf.u, ch);
    static const float kChildYawAdd = std::getenv("OMC_CHILD_YAW_ADD")
        ? float(std::atof(std::getenv("OMC_CHILD_YAW_ADD"))) * 0.01745329252f : 0.0f;
    static const float kChildScale = std::getenv("OMC_CHILD_SCALE")
        ? float(std::atof(std::getenv("OMC_CHILD_SCALE"))) : 1.0f;
    c.world = render::translation(uf.wx, uf.wy, uf.wz) * render::rotation_z(ch.yaw + kChildYawAdd) *
              render::scaling(ch.scale[0] * kChildScale, ch.scale[1] * kChildScale, ch.scale[2] * kChildScale);
    if (ch.sited) c.world = site_child(uf, ch, kChildScale);
    c.seq = rig.current_sequence();
    c.time_ms = rig.current_time();
    c.looped = rig.looped() ? 1 : 0;
    c.alive_ms = ch.alive_ms;
    if (const render::AnimSlot* ts = rig.top_slot(); ts && ts->rate > 0.0f) c.clip_rate = ts->rate;
    c.team = inst.team;
    static const bool kChildEmissive = std::getenv("OMC_CHILD_NO_TEAM_EMISSIVE") == nullptr;
    if (kChildEmissive) c.team_emissive = inst.team_emissive;
    if (!child_look(uf, ch, c)) return;
    const bool self_lit_team = !scene_.construction_child_team &&
        self_lit_model(scene_.self_lit_cache, c.model);
    if (self_lit_team) {
        c.team = {0.0f, 0.0f, 0.0f, -1.0f};
        c.team_emissive = {0.0f, 0.0f, 0.0f, -1.0f};
    }
    scene_.note_part(uf.u.id, c);
    scene.push_back(c);
}

void SceneEmitter::emit_unit_children(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (u.id >= scene_.driver.actors.size() || !models_ || !ui_store_ || !cat_) return;
    render::ActorInstance& host = scene_.driver.actors[u.id];
    for (std::size_t ci = 0; ci < host.children.size();) {
        render::ActorChild& ch = host.children[ci];
        if (!ch.rig && !start_child(uf, ch)) {
            ++ci;
            continue;
        }
        const bool kept = ch.addition ? emit_child_addition(uf, ch) : advance_child(uf, ch);
        if (!kept) {
            host.children.erase(host.children.begin() + long(ci));
            continue;
        }
        if (!ch.addition) emit_child(uf, ch);
        ++ci;
    }
}

bool self_lit_model(std::unordered_map<std::uint64_t, bool>& cache, const formats::Model* m) {
    if (!m) return false;
    auto it = cache.find(model_cache_key(m));
    if (it == cache.end()) {
        bool lit = false;
        for (const formats::M3Material& mm : m->materials) {
            if (mm.emis_op != 4) continue;
            std::string dif, emi;
            for (const formats::M3Layer& ly : mm.layers) {
                if (ly.usage == "Diffuse") dif = ly.image_path;
                else if (ly.usage == "Emissive") emi = ly.image_path;
            }
            if (!emi.empty() && emi == dif) lit = true;
        }
        it = cache.emplace(model_cache_key(m), lit).first;
    }
    return it->second;
}

static void trace_carry(const Unit& u, const formats::Model* cm, const render::Mat4& att, const std::array<float,
                        3>& ms,
    std::array<float, 2> at, std::array<float, 2> dir, float cs, std::array<float, 3> off) {
    static int carry_traced = 0;
    if (carry_traced < 24) {
        ++carry_traced;
        std::fprintf(stderr,
            "[carry] unit %u %s at (%.2f, %.2f) facing (%.2f, %.2f) scale %.3f off %.3f %.3f %.3f verts %u bounds z %.3f..%.3f x %.3f..%.3f\n",
                     unsigned(u.id), u.catalog_id.c_str(), double(at[0]), double(at[1]), double(dir[0]),
                         double(dir[1]), double(cs), double(off[0]), double(off[1]), double(off[2]),
                             unsigned(cm->vertex_count),
                     double(cm->bounds_min[2]), double(cm->bounds_max[2]), double(cm->bounds_min[0]),
                         double(cm->bounds_max[0]));
        std::fprintf(stderr,
            "[carry]   hardpoint axes |x| %.3f |y| %.3f |z| %.3f  x=(%.2f,%.2f,%.2f) z=(%.2f,%.2f,%.2f)  body scale %.3f %.3f %.3f\n",
                     double(std::sqrt(att.m[0] * att.m[0] + att.m[1] * att.m[1] + att.m[2] * att.m[2])),
                     double(std::sqrt(att.m[4] * att.m[4] + att.m[5] * att.m[5] + att.m[6] * att.m[6])),
                     double(std::sqrt(att.m[8] * att.m[8] + att.m[9] * att.m[9] + att.m[10] * att.m[10])),
                         double(att.m[0]), double(att.m[1]), double(att.m[2]),
                     double(att.m[8]), double(att.m[9]), double(att.m[10]), double(ms[0]), double(ms[1]),
                         double(ms[2]));
    }
}

bool SceneEmitter::emit_unit_carry(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const std::array<float, 3>& ms = uf.ms;
    if (u.carrying <= 0) return true;
    float fx = 0.0f, fy = 0.0f;
    if (u.id < scene_.prev_pos.size() && u.id < scene_.curr_pos.size()) {
        fx = scene_.curr_pos[u.id].x - scene_.prev_pos[u.id].x;
        fy = scene_.curr_pos[u.id].y - scene_.prev_pos[u.id].y;
    }
    const float fl = std::sqrt(fx * fx + fy * fy);
    float ox, oy, oz = 0.55f;
    render::Mat4 att{};
    const formats::Model* wmesh =
        u.id < scene_.driver.actors.size() ? scene_.driver.actors[u.id].model : nullptr;
    const int wseq = inst.seq;
    const float wclock =
        u.id < scene_.driver.actors.size() ? scene_.driver.actors[u.id].current_time() : 0.0f;
    if (wmesh && render::attachment_transform(*wmesh, "Ref_Hardpoint",
                                              wseq >= 0 ? std::uint32_t(wseq) : 0u, wclock,
                                              att)) {
        const float lx = att.m[12] * ms[0], ly = att.m[13] * ms[1];
        oz = att.m[14] * ms[2];
        float cf = fl > 1e-3f ? fx / fl : 1.0f;
        float sf = fl > 1e-3f ? fy / fl : 0.0f;
        static const bool kOffsetQuarter = std::getenv("OMC_CARRY_OFFSET_NO_QUARTER") == nullptr;
        if (kOffsetQuarter) { const float t = cf; cf = -sf; sf = t; }
        ox = lx * cf - ly * sf;
        oy = lx * sf + ly * cf;
    } else {
        const float off = uf.visual_r + 0.15f;
        ox = fl > 1e-3f ? fx / fl * off : off;
        oy = fl > 1e-3f ? fy / fl * off : 0.0f;
    }
    float cs = ms[0];
    static const char* const kCarryScale = std::getenv("OMC_CARRY_SCALE");
    if (kCarryScale) cs = float(std::atof(kCarryScale));
    const formats::Model* cm = nullptr;
    if (models_ && ui_store_ && u.carry_source != sim::kNoTarget &&
        u.carry_source < world_.units().size()) {
        const std::string& src = world_.units()[u.carry_source].catalog_id;
        if (!src.empty()) cm = models_->carry_model(*ui_store_, src);
    }
    if (!cm) return false;
    static const bool kCarryTrace = std::getenv("OMC_CARRY_TRACE") != nullptr;
    if (kCarryTrace) trace_carry(u, cm, att, ms, {uf.wx, uf.wy}, {fx, fy}, cs, {ox, oy, oz});
    render::SceneInstance chunk;
    chunk.model = cm;
    chunk.source_id = render::source_id(render::SourceKind::Carry, u.id);
    chunk.world = render::translation(uf.wx + ox, uf.wy + oy, uf.wz + oz) *
                  render::scaling(cs, cs, cs);
    static const bool kCarryTurn = std::getenv("OMC_CARRY_UNTURNED") == nullptr;
    if (kCarryTurn && fl > 1e-3f) {
        render::Mat4 hp = att;
        const bool has_hp = std::fabs(hp.m[0]) + std::fabs(hp.m[1]) + std::fabs(hp.m[2]) > 1e-3f;
        if (!has_hp) hp = render::scaling(1.0f, 1.0f, 1.0f);
        hp.m[12] = 0.0f; hp.m[13] = 0.0f; hp.m[14] = 0.0f;
        static const float kCarryQuarter = std::getenv("OMC_CARRY_YAW_NO_QUARTER") ? 0.0f : 1.5707963f;
        chunk.world = render::translation(uf.wx + ox, uf.wy + oy, uf.wz + oz) * render::rotation_z(std::atan2(fy,
            fx) + kCarryQuarter) * hp *
                      render::scaling(cs, cs, cs);
    }
    chunk.team = {0, 0, 0, -1.0f};
    static const bool kCarrySeq = std::getenv("OMC_CARRY_SEQ") != nullptr;
    chunk.seq = (!cm->sequences.empty() && kCarrySeq) ? render::select_sequence(*cm, {"Stand"}, u.id) : -1;
    chunk.time_ms = float(clock_ms_);
    scene.push_back(chunk);
    return true;
}

}

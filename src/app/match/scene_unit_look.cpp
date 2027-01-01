#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

#include "omc/campaign/unit_films.hpp"
#include "omc/formats/film_name.hpp"
#include "omc/render/attach_pose.hpp"

namespace omc::app {

void SceneEmitter::unit_illusion(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    if (!scene_.halluc_look_resolved) {
        scene_.halluc_look_resolved = true;
        scene_.halluc_look = cat_->hallucination_look();
        if (scene_.halluc_look) scene_.halluc_tag = behavior_id_hash(scene_.halluc_look->behavior);
    }
    if (scene_.halluc_look && !u.behaviors.empty()) {
        bool illusion = false;
        for (const sim::BehaviorInstance& b : u.behaviors)
            if (b.src == scene_.halluc_tag || b.present_src == scene_.halluc_tag) { illusion = true; break; }
        if (illusion) {
            const bool own_side = cfg_.human_player < 0 || u.player == cfg_.human_player ||
                                  world_.are_allied(u.player, cfg_.human_player);
            if (own_side || world_.revealed_to(cfg_.human_player, u.id)) {
                static const bool kBlendOld = std::getenv("OMC_HALLUC_TINT_BLEND_OLD") != nullptr;
                float ft = 1.0f, fo = 1.0f;
                if (!kBlendOld) {
                    if (scene_.halluc_since_ms.size() <= u.id) scene_.halluc_since_ms.resize(std::size_t(u.id) + 1,
                        -1.0);
                    double& since = scene_.halluc_since_ms[u.id];
                    if (since < 0.0) since = clock_ms_;
                    const float age_s = float((clock_ms_ - since) * 0.001);
                    if (scene_.halluc_look->tint_blend_s > 0.0f) ft = std::clamp(age_s / scene_.halluc_look->tint_blend_s, 0.0f, 1.0f);
                    if (scene_.halluc_look->opacity_blend_s > 0.0f) fo = std::clamp(age_s / scene_.halluc_look->opacity_blend_s, 0.0f, 1.0f);
                }
                for (int k = 0; k < 3; ++k)
                    inst.tint[std::size_t(k)] += (scene_.halluc_look->tint[std::size_t(k)] - inst.tint[std::size_t(k)]) * ft;
                const float op = inst.opacity + (scene_.halluc_look->opacity - inst.opacity) * fo;
                if (op < inst.opacity) inst.opacity = op;
            }
        } else if (u.id < scene_.halluc_since_ms.size()) {
            scene_.halluc_since_ms[u.id] = -1.0;
        }
    } else if (u.id < scene_.halluc_since_ms.size()) {
        scene_.halluc_since_ms[u.id] = -1.0;
    }
}

void SceneEmitter::unit_colour(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const int shown_player = u.mimic_player >= 0 ? u.mimic_player : u.player;
    inst.team = team_colour_for(cat_, shown_player, uf.selected);
    inst.team_emissive = team_emissive_for(cat_, shown_player);
    inst.opacity = uf.body_opacity;
    if (!cat_ || u.player < 0 || u.catalog_id.empty()) return;
    const bool unpowered = sim::power_disabled(u);
    const bool depleted = u.is_gas && u.resource_left <= 0 && u.speed.raw() == 0;
    if (unpowered || depleted) {
        const std::string key = u.catalog_id + (unpowered ? "#unpowered" : "#depleted");
        auto tit = scene_.tint_cache.find(key);
        if (tit == scene_.tint_cache.end()) {
            static const bool kTintAny = std::getenv("OMC_UNPOWERED_TINT_ANY_ROW") != nullptr;
            const auto t = unpowered ? cat_->actor_tint(u.catalog_id, "BehaviorLevel.PowerUser", kTintAny
                ? "Level 0" : ".Start; Level 0")
                                     : cat_->actor_tint(u.catalog_id, "Behavior.Harvestable", ".Deplete");
            tit = scene_.tint_cache.emplace(key, t).first;
        }
        if (tit->second) inst.tint = *tit->second;
    }
    if (u.id < scene_.driver.actors.size() && scene_.driver.actors[u.id].bus_tint_set)
        for (int k = 0; k < 3; ++k) inst.tint[std::size_t(k)] = scene_.driver.actors[u.id].bus_tint[k];
    unit_illusion(uf);
}

int SceneEmitter::burn_state(UnitFrame& uf, const std::vector<MeleeModels::BurnState>& bstates) {
    const Unit& u = uf.u;
    int want = -1;
    if (!bstates.empty() && !u.constructing) {
        const double life = u.hp.to_double() / u.hp_max.to_double();
        const double sh = u.shields_max.raw() > 0 ? u.shields.to_double() / u.shields_max.to_double() : 1.0;
        for (std::size_t bi = 0; bi < bstates.size(); ++bi) {
            const std::string& sname = bstates[bi].state;
            const bool on = sname == "LightSmoke"   ? (life < 0.666 && life >= 0.5)
                            : sname == "HeavySmoke" ? (life < 0.5 && life >= 0.333)
                            : sname == "Fire"       ? (life < 0.333)
                            : sname == "ProtossFire" ? (sh < 0.25 && life < 0.75)
                                                     : false;
            if (on) want = int(bi);
        }
    }
    return want;
}

MatchScene::BurnFx SceneEmitter::start_burning(UnitFrame& uf, int want) {
    const Unit& u = uf.u;
    const formats::Model* m = uf.m;
    MatchScene::BurnFx bf;
    bf.state = want;
    bf.start_ms = clock_ms_;
    std::vector<int> pts;
    data::match_attach(m->attachments, "Damage", pts);
    static const bool kQueryOld = std::getenv("OMC_ATTACH_QUERY_OLD") != nullptr;
    if (kQueryOld) pts.clear();
    for (std::size_t ai = 0; kQueryOld && ai < m->attachments.size(); ++ai)
        if (m->attachments[ai].name.find("Damage") != std::string::npos) pts.push_back(int(ai));
    std::uint64_t h = 0x9E3779B97F4A7C15ull * (u.id + 1) + std::uint64_t(want);
    for (std::size_t k = pts.size(); k > 1; --k) {
        h ^= h >> 33; h *= 0xff51afd7ed558ccdull; h ^= h >> 33;
        std::swap(pts[k - 1], pts[std::size_t(h % k)]);
    }
    const std::size_t keep = std::min(pts.size(), std::max<std::size_t>(2,
        std::size_t(double(pts.size()) * 0.25 + 0.5)));
    pts.resize(keep);
    bf.points = std::move(pts);
    return bf;
}

void SceneEmitter::unit_flames(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const formats::Model* m = uf.m;
    static const bool kLiftedBurnOld = std::getenv("OMC_LIFTED_BURN_OLD") != nullptr;
    if (!(models_ && ui_store_ && m && u.player >= 0 && (u.speed.raw() == 0 || !kLiftedBurnOld) &&
        !u.catalog_id.empty() && u.hp_max.raw() > 0)) return;
    const auto& bstates = models_->burn_states(*ui_store_, u.catalog_id);
    const int want = burn_state(uf, bstates);
    auto bit = scene_.burning.find(u.id);
    if (want < 0) {
        if (bit != scene_.burning.end()) scene_.burning.erase(bit);
        return;
    }
    if (bit == scene_.burning.end() || bit->second.state != want)
        bit = scene_.burning.insert_or_assign(u.id, start_burning(uf, want)).first;
    const formats::Model* fm = bstates[std::size_t(want)].model;
    const int bseq = render::select_sequence(*fm, {"Birth"}, u.id);
    const int sseq = render::select_sequence(*fm, {"Stand"}, u.id);
    const float blen = (bseq >= 0 &&
        std::size_t(bseq) < fm->sequences.size()) ? float(fm->sequences[std::size_t(bseq)].length_ms()) : 0.0f;
    const float slen = (sseq >= 0 &&
        std::size_t(sseq) < fm->sequences.size()) ? float(fm->sequences[std::size_t(sseq)].length_ms()) : 0.0f;
    const double burnt = clock_ms_ - bit->second.start_ms;
    const float t = float(burnt);
    render::HostPose host;
    host.model = m;
    host.seq = inst.seq;
    host.time_ms = inst.time_ms;
    for (int ai : bit->second.points) {
        render::Mat4 att;
        if (!render::point_transform(host, ai, att)) continue;
        render::SceneInstance fl;
        fl.model = fm;
        fl.source_id = render::source_id(render::SourceKind::Flame, uf.u.id, ai);
        const render::Mat4 hw = inst.world * att;
        fl.world = render::translation(hw.m[12], hw.m[13], hw.m[14]);
        if (t < blen && bseq >= 0) {
            fl.seq = bseq;
            render::show_clip(fl, render::ClipClock{burnt, burnt, 0});
        } else {
            fl.seq = sseq >= 0 ? sseq : bseq;
            render::show_clip(fl, render::clip_clock(burnt - double(blen), double(slen)), double(blen));
        }
        fl.team = {0, 0, 0, -1.0f};
        uf.burn_flames.push_back(fl);
    }
}

void SceneEmitter::cloak_energy(UnitFrame& uf) {
    render::SceneInstance& inst = uf.inst;
    static const bool kEnergyOld = std::getenv("OMC_CLOAK_ENERGY_OLD") != nullptr;
    const render::CloakEnergy& ce = uf.cloak_state.look.energy;
    if (!kEnergyOld && ce.on) {
        inst.fx_model = scene_.cloak_look.model();
        inst.fx_material = scene_.cloak_look.energy_material();
        static const bool kEnergyEmisOld = std::getenv("OMC_CLOAK_ENERGY_EMIS_OLD") != nullptr;
        for (int k = 0; k < 3; ++k) inst.fx.cloak_e[k] = ce.rgb[k] * (kEnergyEmisOld ? 1.0f : ce.emis);
        if (!kEnergyEmisOld)
            for (int k = 0; k < 4; ++k) inst.fx.cloak_e_f[k] = ce.fresnel[k];
        inst.fx.cloak_e[3] = ce.level;
        inst.fx.cloak_m[0] = ce.mul;
        inst.fx.cloak_m[1] = ce.add;
        inst.fx.cloak_m[2] = float(ce.channel);
        inst.fx.cloak_m[3] = 1.0f;
        inst.fx.cloak_uv[0] = ce.tiling[0];
        inst.fx.cloak_uv[1] = ce.tiling[1];
        inst.fx.cloak_uv[2] = ce.offset[0];
        inst.fx.cloak_uv[3] = ce.offset[1];
    }
}

void SceneEmitter::cloak_sections(UnitFrame& uf) {
    render::SceneInstance& inst = uf.inst;
    static const bool kSectionsOld = std::getenv("OMC_CLOAK_SECTIONS_OLD") != nullptr;
    const render::CloakSection& cb = uf.cloak_state.look.base;
    const render::CloakSection& ca = uf.cloak_state.look.alpha;
    if (!kSectionsOld && (cb.on || ca.on)) {
        if (!inst.fx_model) {
            inst.fx_model = scene_.cloak_look.model();
            inst.fx_material = scene_.cloak_look.section_material();
        }
        const auto put = [](const render::CloakSection& c, float* lv, float* uv) {
            lv[0] = c.mul;
            lv[1] = c.add;
            lv[2] = c.level;
            lv[3] = c.on ? c.weight : 0.0f;
            uv[0] = c.tiling[0];
            uv[1] = c.tiling[1];
            uv[2] = c.offset[0];
            uv[3] = c.offset[1];
        };
        put(cb, inst.fx.cloak_b, inst.fx.cloak_buv);
        put(ca, inst.fx.cloak_a, inst.fx.cloak_auv);
        for (int k = 0; k < 3; ++k) inst.fx.cloak_env[k] = ca.env[k];
        static const bool kAlphaUnderOld = std::getenv("OMC_CLOAK_ALPHA_UNDER_OLD") != nullptr;
        inst.fx.cloak_env[3] = float((ca.on ? ca.channel : cb.channel) + 1 + (kAlphaUnderOld ? 0 : 16));
        static const bool kEnvFresnelOld = std::getenv("OMC_CLOAK_ENV_FRESNEL_OLD") != nullptr;
        if (!kEnvFresnelOld)
            for (int k = 0; k < 4; ++k) inst.fx.cloak_env_f[k] = ca.env_fresnel[k];
    }
}

static const float kCloakOpacity = 0.45f;
static const float kCloakDisplaceStrength = 5.0f;
static const float kCloakUvPerStrength = 0.002f;

void SceneEmitter::unit_effect(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    inst.source_id = render::source_id(render::SourceKind::Unit, u.id);
    inst.trail_id = u.id + 1;
    inst.trail_time_s = float(clock_ms_ * 0.001);
    if (uf.cloak_fx) {
        inst.fx.kind = render::FxKind::Cloak;
        inst.fx.t = float(clock_ms_ * 0.001);
        static const bool kLookOld = std::getenv("OMC_CLOAK_LOOK_OLD") != nullptr;
        if (!kLookOld && scene_.cloak_look.valid() && uf.cloak_state.seq >= 0) {
            inst.fx.p0[0] = uf.cloak_state.look.opacity;
            inst.fx.p0[1] = uf.cloak_state.look.strength * kCloakUvPerStrength;
            cloak_energy(uf);
            cloak_sections(uf);
        } else {
            inst.fx.p0[0] = uf.cloak_enemy && scene_.cloak_enemy_look == 1 ? 0.0f : kCloakOpacity;
            inst.fx.p0[1] = kCloakDisplaceStrength * kCloakUvPerStrength;
        }
    } else if (u.constructing && u.warp_forming && !armed_.draws_warp_in(ctx_, u.catalog_id, inst.model)) {
        double p = u.build_progress.to_double();
        if (!(p >= 0.0)) p = 0.0;
        if (p > 1.0) p = 1.0;
        inst.fx.kind = render::FxKind::Dissolve;
        inst.fx.p0[0] = float(p);
        inst.fx.p0[1] = inst.team[0];
        inst.fx.p0[2] = inst.team[1];
        inst.fx.p0[3] = inst.team[2];
    }
}

void SceneEmitter::unit_highlights(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const bool targeting = armed_.attack || armed_.casting();
    if (targeting && u.id == pointer_.hover_unit) {
        const float leg = 0.15f;
        float ph = std::fmod(float(clock_ms_ * 0.001), 2.0f * leg) / leg;
        if (ph > 1.0f) ph = 2.0f - ph;
        const float a[3] = {1.0f, 192.0f / 255.0f, 192.0f / 255.0f}, b[3] = {1.0f, 128.0f / 255.0f, 128.0f / 255.0f};
        for (int k = 0; k < 3; ++k) inst.tint[std::size_t(k)] *= a[k] + (b[k] - a[k]) * ph;
    }
    static const bool kUpgradeFlashOld = std::getenv("OMC_UPGRADE_FLASH_OLD") != nullptr;
    if (kUpgradeFlashOld && u.player >= 0 && std::size_t(u.player) < scene_.upg_flash_s.size() &&
        scene_.upg_flash_s[std::size_t(u.player)] > 0.0f &&
        u.speed.raw() != 0) {
        const float f = scene_.upg_flash_s[std::size_t(u.player)] / 0.5f;
        const float hdr = 1.0f + 9.0f * f;
        for (int k = 0; k < 3; ++k) inst.tint[std::size_t(k)] *= hdr;
    }
}

void SceneEmitter::unit_morph_show(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    if (scene_.morph_transition_models && world_.is_morphing(u.id) && !world_.is_morph_delayed(u.id))
        if (const MatchScene::MorphShow* show = scene_.morph_show(ctx_, order_rules_, u)) {
            const double elapsed = (u.morph_total - u.morph_timer).to_double();
            if (elapsed >= show->delay_s) {
                inst.model = show->model;
                inst.seq = show->seq;
                const double run_ms = (elapsed - show->delay_s) * 1000.0;
                render::show_clip(inst, render::ClipClock{run_ms, std::min(double(show->len_ms), run_ms), 0});
                if (show->stand_seq >= 0 && show->stand_ms > 0.0f && run_ms > double(show->len_ms)) {
                    inst.seq = show->stand_seq;
                    render::show_clip(inst, render::clip_clock(run_ms - double(show->len_ms), double(show->stand_ms)), double(show->len_ms));
                }
                inst.blend_seq = -1;
                inst.blend_weight = 0.0f;
                inst.turret_bone = -1;
                inst.global_layers.clear();
            }
        }
}

static void seed_slot(render::ActorInstance& a) {
    for (const render::ActorEventRule& r : a.event_rules) {
        if (r.verb != "TextureSelectBySlot" || r.head != "ActorCreation" || !r.filters.empty() || r.args.empty() || r.args[0] != "main") continue;
        a.slot_chosen = true;
        a.slot_wish.clear();
        for (std::size_t i = 1; i < r.args.size(); ++i) a.slot_wish += r.args[i] + " ";
    }
}

static void seed_textures(render::ActorInstance& a, const std::vector<std::string>& researched) {
    a.textures_seeded = true;
    std::vector<std::string> had;
    for (const std::string& upgrade : researched)
        for (const render::ActorEventRule& r : a.event_rules)
            if (r.verb == "TextureSelectById" && r.head == "Upgrade" && r.subject == upgrade && r.sub == "Add" && r.filters.empty() && !r.args.empty() &&
                (r.target.empty() || r.target == "::Self" || r.target == "::Main") &&
                std::find(a.texture_picks.begin(), a.texture_picks.end(), r.args[0]) == a.texture_picks.end())
                had.push_back(r.args[0]);
    a.texture_picks.insert(a.texture_picks.begin(), had.begin(), had.end());
}

static std::vector<MeleeModels::TexturePick> texture_picks(render::ActorInstance* a, const sim::World& world, const campaign::RoomState& room, const Unit& u,
                                                           const formats::Model& body) {
    std::vector<MeleeModels::TexturePick> picks;
    for (const campaign::UnitTexture& t : room.textures)
        if (t.unit == std::int64_t(u.id) + 1 && formats::film_file(t.file) && video::film_layer(body, t.slot).empty()) picks.push_back({std::string(), t.slot, t.file});
    if (const auto own = room.placed_looks.find(std::int64_t(u.id) + 1); own != room.placed_looks.end() && !own->second.second.empty())
        picks.push_back({own->second.second, std::string(), std::string()});
    if (!a) return picks;
    if (!a->textures_seeded && u.player >= 0) seed_textures(*a, world.researched(u.player));
    for (const std::string& id : a->texture_picks) picks.push_back({id, std::string(), std::string()});
    return picks;
}

const formats::Model* SceneEmitter::dressed(render::ActorInstance& actor, const Unit& u, const formats::Model& body) {
    if (!actor.slot_seeded) {
        actor.slot_seeded = true;
        seed_slot(actor);
    }
    const auto& placed = mission_view_.hooks.room.placed_looks;
    const auto own = placed.find(std::int64_t(u.id) + 1);
    const std::string look = own == placed.end() ? std::string() : own->second.first;
    if (!actor.slot_chosen && look.empty()) return &body;
    return models_->dressed_model(*ctx_.store, body, u.catalog_id, look.empty() ? actor.slot_wish : actor.slot_wish + "; RequireAll " + look, u.id * 2654435761u >> 16);
}

void SceneEmitter::emit_unit_body(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    static const bool kTexturesOld = std::getenv("OMC_TEXTURE_SELECT_OLD") != nullptr;
    if (!kTexturesOld && inst.model && models_ && ctx_.store) {
        render::ActorInstance* actor = u.id < scene_.driver.actors.size() ? &scene_.driver.actors[u.id] : nullptr;
        static const bool kSlotOld = std::getenv("OMC_TEXTURE_SLOT_OLD") != nullptr;
        if (!kSlotOld && actor) inst.model = dressed(*actor, u, *inst.model);
        const std::vector<MeleeModels::TexturePick> picks = texture_picks(actor, world_, mission_view_.hooks.room, u, *inst.model);
        if (!picks.empty()) inst.model = models_->textured_model(*ctx_.store, *inst.model, picks, u.catalog_id);
    }
    if (inst.model && !uf.cloak_enemy) {
        if (scene_.pick_pose.size() <= u.id) scene_.pick_pose.resize(std::size_t(u.id) + 1);
        scene_.pick_pose[u.id] = MatchScene::PickPose{inst.model, inst.world, inst.seq, inst.time_ms,
            scene_.pick_frame, inst.tint, inst.opacity};
    }
    uf.fx_look = scene_.fx_host.look(u.id);
    uf.fx_hidden = uf.fx_look && ((uf.fx_look->bus.bus_opacity_set && uf.fx_look->bus.bus_opacity <= 0.0f) ||
                                       (uf.fx_look->bus.bus_visible_set && !uf.fx_look->bus.bus_visible));
    if (uf.fx_look && uf.fx_look->bus.bus_opacity_set &&
        inst.opacity > uf.fx_look->bus.bus_opacity) inst.opacity = uf.fx_look->bus.bus_opacity;
    if (uf.fx_look && uf.fx_look->bus.bus_tint_set)
        for (int k = 0; k < 3; ++k) inst.tint[std::size_t(k)] *= uf.fx_look->bus.bus_tint[k];
    uf.pushed = push_unit_instance(scene, inst, uf.fx_hidden, mission_view_.story_view ? models_ : nullptr,
                                   scene_.driver.default_model, u.catalog_id);
}

static bool blob_shadow_allowed(const data::Catalog& cat, const std::string& unit_id, std::unordered_map<std::string,
                                bool>& cache) {
    auto it = cache.find(unit_id);
    if (it != cache.end()) return it->second;
    bool on = false;
    const std::string token = data::unit_actor_id(cat, unit_id);
    if (!token.empty())
        for (const core::XmlNode& n : cat.resolved("CActorUnit", token))
            if (n.name == "UnitFlags" && n.attr_or("index", "") == "ShowBlobShadow") on = n.attr_or("value", "") == "1";
    return cache.emplace(unit_id, on).first->second;
}

void SceneEmitter::emit_unit_blob(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (blob_model && uf.pushed && !uf.cloak_enemy && !u.burrowed && blob_span > 1e-3f && u.radius.raw() > 0 &&
        blob_shadow_allowed(*cat_, (*uf.shown_id), scene_.blob_allowed_cache)) {
        const MatchScene::BlobShadowSpec& bs = uf.shown_flying ? blob_flyer : blob_ground;
        auto born = scene_.blob_born_ms.find(u.id);
        if (born == scene_.blob_born_ms.end()) born = scene_.blob_born_ms.emplace(u.id,
            scene_.cloak_clock_ms).first;
        const float age_s = float((scene_.cloak_clock_ms - born->second) * 0.001);
        const float fade = bs.fade_in_s > 0.0f ? std::min(1.0f, std::max(0.0f, age_s / bs.fade_in_s)) : 1.0f;
        const float side = 2.0f * float(u.radius.to_double()) * (1.0f + bs.radius_pct);
        const float k = side / blob_span;
        render::SceneInstance blob;
        blob.model = blob_model;
        blob.world = render::translation(uf.wx, uf.wy, ground_z_at(uf.wx, uf.wy) + 0.02f) * render::scaling(k, k, 1.0f);
        blob.team = {0.0f, 0.0f, 0.0f, -1.0f};
        blob.seq = -1;
        blob.opacity = bs.alpha * bs.peak * fade * uf.body_opacity;
        scene.push_back(blob);
    }
}

void SceneEmitter::emit_unit_glazes(UnitFrame& uf) {
    render::SceneInstance& inst = uf.inst;
    if (uf.fx_look && !uf.fx_hidden && models_ && inst.model && !uf.cloak_enemy)
        for (const UnitGlaze& g : uf.fx_look->glazes) {
            if (!g.model || g.seq < 0) continue;
            const MeleeModels::Glazed gm = models_->glazed_model(*inst.model, *g.model);
            render::SceneInstance over = inst;
            over.model = gm.model;
            over.world = inst.world * render::scaling(1.01f, 1.01f, 1.01f);
            over.fx = render::InstanceFX{};
            over.trail_id = 0;
            over.global_layers.push_back({gm.first_seq + std::uint32_t(g.seq), g.time_ms});
            scene.push_back(over);
        }
}

void SceneEmitter::emit_unit_creep(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    if (creep_engulf && inst.model && !uf.cloak_enemy && !uf.fx_hidden && !u.flying && !u.loaded) {
        auto eit = scene_.engulf_units.find(u.catalog_id);
        if (eit == scene_.engulf_units.end()) eit = scene_.engulf_units.emplace(u.catalog_id,
            creep_engulf_unit(*cat_, scene_.engulf_spec, u.catalog_id)).first;
        const CreepEngulfUnit& ce = eit->second;
        if (ce.engulfable) {
            if (scene_.creep_engulf_level.size() <= u.id) scene_.creep_engulf_level.resize(std::size_t(u.id) + 1,
                0.0f);
            float& level = scene_.creep_engulf_level[u.id];
            static const bool kEngulfCoverOld = std::getenv("OMC_CREEP_ENGULF_COVER_OLD") != nullptr;
            const bool on_creep = kEngulfCoverOld ? engulf_grid->creep_near(u.x, u.y, u.radius)
                                                  : creep_engulf_covered(*engulf_grid, u.x, u.y, u.radius);
            level = creep_engulf_step(level, ce.height.solid + ce.height.fade, on_creep, ce.grow, ce.shrink,
                engulf_dt_s);
            if (level > 0.0f) {
                const MeleeModels::Glazed gm = models_->glazed_model(*inst.model, scene_.creep_model);
                render::SceneInstance over = inst;
                over.model = gm.model;
                over.world = inst.world * render::scaling(1.01f, 1.01f, 1.01f);
                over.fx = engulf_fx;
                over.fx.p1[1] = 0.0f;
                over.fx.cloak[0] = 1.0f;
                over.fx.cloak[1] = creep_engulf_solid_top(ce.height, inst.world.m[14], level);
                over.fx.cloak[2] = ce.height.fade;
                over.fx.cloak[3] = engulf_fx.cloak[3];
                over.coverage = &scene_.creep_coverage;
                over.trail_id = 0;
                over.global_layers.clear();
                scene.push_back(over);
            }
        }
    }
}

void SceneEmitter::keep_unit_snapshot(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    FogView::Snapshot s;
    s.inst = inst;
    s.inst.team = team_colour_for(cat_, u.player, false);
    s.inst.tint = render::SceneInstance{}.tint;
    s.inst.blend_seq = -1;
    s.inst.blend_weight = 0.0f;
    s.inst.trail_id = 0;
    s.catalog_id = u.catalog_id;
    s.player = u.player;
    s.x = float(u.x.to_double());
    s.y = float(u.y.to_double());
    s.minimap_radius = float(u.minimap_radius.to_double());
    s.constructing = u.constructing;
    s.build_progress = float(u.build_progress.to_double());
    if (const auto sp = fog_view_.splat_frame.find(u.id); sp != fog_view_.splat_frame.end()) {
        s.splat = sp->second;
        s.has_splat = true;
    }
    if (u.id < scene_.bound_cat.size() && scene_.bound_cat[u.id] != world_.morph_shown_id(u.id) &&
        scene_.model_can_wait(ctx_, camera_, mission_view_.story_view, u.catalog_id, s.x, s.y))
        s.late = std::make_shared<const RememberedBuilding>(RememberedBuilding::of(u));
    fog_view_.snapshots[u.id] = std::move(s);
}

}

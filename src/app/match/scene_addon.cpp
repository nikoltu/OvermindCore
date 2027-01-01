#include "scene_emitter.hpp"

namespace omc::app {

static void ladder_pose(const formats::Model& m, const std::vector<std::vector<std::string>>& ladder, double p,
                        float total,
    int& seq, float& t) {
    seq = -1;
    t = 0.0f;
    if (ladder.empty()) return;
    const double now = p * double(total);
    std::vector<double> len(ladder.size(), -1.0);
    double fixed = 0.0;
    int stands = 0;
    for (std::size_t si = 0; si < ladder.size(); ++si) {
        const bool stand = std::find(ladder[si].begin(), ladder[si].end(), "Stand") != ladder[si].end();
        const int sq = render::select_sequence(m, ladder[si], 0);
        if (!stand && sq >= 0) {
            len[si] = double(m.sequences[std::size_t(sq)].length_ms());
            fixed += len[si];
        } else {
            ++stands;
        }
    }
    const double each = stands > 0 && fixed < double(total) ? (double(total) - fixed) / double(stands)
                                                           : double(total) / double(ladder.size());
    double at = 0.0;
    for (std::size_t si = 0; si < ladder.size(); ++si) {
        const double span = len[si] >= 0.0 ? len[si] : each;
        if (now < at + span || si + 1 == ladder.size()) {
            seq = render::select_sequence(m, ladder[si], 0);
            if (seq >= 0) {
                const double clip = double(m.sequences[std::size_t(seq)].length_ms());
                const double in = now - at;
                t = float(len[si] >= 0.0 ? std::min(in, clip) : (clip > 0.0 ? std::fmod(in, clip) : 0.0));
            }
            return;
        }
        at += span;
    }
}

void SceneEmitter::emit_addon_body(const Unit& host, const std::string& aid, double p, float total, float fx,
                                   float fy, float fz) {
    const float face = cat_->unit_facing_radians(aid);
    if (const formats::Model* am = models_->ensure(*ui_store_, aid)) {
        render::SceneInstance inst;
        inst.model = am;
        inst.source_id = render::source_id(render::SourceKind::Addon, host.id);
        const std::array<float, 3> s = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_, aid));
        inst.world = render::translation(fx, fy, fz) * render::rotation_z(face + 1.5707963f) * render::scaling(s[0],
            s[1], s[2]);
        ladder_pose(*am, scene_.construction_ladder(ctx_, aid), p, total, inst.seq, inst.time_ms);
        if (inst.seq < 0) inst.seq = render::select_sequence(*am, {"Stand"}, 0);
        inst.team = team_colour_for(cat_, host.player, false);
        inst.team_emissive = team_emissive_for(cat_, host.player);
        scene.push_back(inst);
    }
}

void SceneEmitter::emit_addon_frame(const Unit& host, const std::string& aid, double p, float total, float fx,
                                    float fy, float fz) {
    float sc3[3] = {1.0f, 1.0f, 1.0f};
    const std::string child = aid + "Build";
    if (const formats::Model* sm = models_->scaffold_model(*ui_store_, child, sc3)) {
        std::vector<std::vector<std::string>> ladder;
        for (const data::Catalog::ActorRule& r : cat_->actor_rules(child, "CActorModel"))
            if (r.head == "ActorCreation" && r.verb == "Create" && !r.args.empty()) {
                auto l = cat_->actor_progress_stages(r.args[0]);
                if (!l.empty()) ladder = std::move(l);
            }
        render::SceneInstance c;
        c.model = sm;
        c.source_id = render::source_id(render::SourceKind::AddonFrame, host.id);
        float cyaw = 0.0f;
        if (auto f = cat_->actor_host_forward(child)) cyaw = std::atan2(f->second, f->first) + 1.5707963f;
        c.world = render::translation(fx, fy, fz) * render::rotation_z(cyaw) * render::scaling(sc3[0], sc3[1], sc3[2]);
        ladder_pose(*sm, ladder, p, total, c.seq, c.time_ms);
        c.team = team_colour_for(cat_, host.player, false);
        c.team_emissive = team_emissive_for(cat_, host.player);
        static const bool kFrameTeamOld = std::getenv("OMC_ADDON_FRAME_TEAM_OLD") != nullptr;
        if (!kFrameTeamOld && !scene_.construction_child_team &&
            self_lit_model(scene_.self_lit_cache, c.model)) {
            c.team = {0.0f, 0.0f, 0.0f, -1.0f};
            c.team_emissive = {0.0f, 0.0f, 0.0f, -1.0f};
        }
        scene.push_back(c);
    }
}

void SceneEmitter::emit_addon(const Unit& host) {
    if (!host.alive || host.addon_building == 0) {
        if (host.id < scene_.addon_total_ms.size()) scene_.addon_total_ms[host.id] = 0.0f;
        return;
    }
    if (fog_ready && host.player != cfg_.human_player && !MatchSound::audible(ctx_, host)) return;
    const std::string key = host.catalog_id + "#" + std::to_string(host.addon_building);
    auto ait = scene_.addon_ids.find(key);
    if (ait == scene_.addon_ids.end()) {
        sim::Unit body;
        const bool ok = addon_body_factory(*cat_)(host, host.addon_building, body);
        ait = scene_.addon_ids.emplace(key, ok ? body.catalog_id : std::string()).first;
    }
    if (ait->second.empty()) return;
    const std::string& aid = ait->second;
    if (scene_.addon_total_ms.size() <= host.id) scene_.addon_total_ms.resize(host.id + 1, 0.0f);
    const float left_ms = float(host.addon_build_left.to_double() * 1000.0);
    if (left_ms > scene_.addon_total_ms[host.id]) scene_.addon_total_ms[host.id] = left_ms;
    const float total = scene_.addon_total_ms[host.id];
    const double p = total > 0.0f ? std::clamp(1.0 - double(left_ms) / double(total), 0.0, 1.0) : 0.0;
    sim::Fixed ax, ay;
    sim::World::addon_slot(host, host.x, host.y, ax, ay);
    const float fx = float(ax.to_double()), fy = float(ay.to_double()), fz = ground_z_at(fx, fy);
    emit_addon_body(host, aid, p, total, fx, fy, fz);
    emit_addon_frame(host, aid, p, total, fx, fy, fz);
}

void SceneEmitter::emit_addons() {
    static const bool kAddonView = std::getenv("OMC_NO_ADDON_BUILD_VIEW") == nullptr;
    if (!kAddonView || !cat_ || !models_ || !ui_store_) return;
    for (const Unit& host : world_.units()) emit_addon(host);
}

}

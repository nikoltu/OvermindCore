#include "match_internal.hpp"

#include "omc/render/attach_pose.hpp"
#include "omc/render/clip_clock.hpp"

namespace omc::app {

std::string MatchScene::zone_marker_of(const MatchContext& ctx, const std::string& unit_id) const {
    std::unordered_map<std::string, std::string>& cache = zone_marker_names;
    if (!ctx.cat || unit_id.empty()) return {};
    auto it = cache.find(unit_id);
    if (it != cache.end()) return it->second;
    std::string found;
    for (const std::string& ab : ctx.cat->array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const data::Catalog::Entry* e = ctx.cat->find("CAbil", ab);
        if (!e || e->tag != "CAbilEffectTarget") continue;
        found = ctx.cat->ability_point_marker(ab);
        if (!found.empty()) break;
    }
    return cache.emplace(unit_id, found).first->second;
}

const std::vector<std::pair<std::string, std::string>>& MatchScene::upgrade_model_swaps(const std::string& unit_id) const {
    auto it = model_swaps.find(unit_id);
    if (it != model_swaps.end()) return it->second;
    std::vector<std::pair<std::string, std::string>> out;
    if (actors) {
        if (const data::CActorUnit* a = actors->actor_for_unit(unit_id)) {
            for (const data::ActorRule& r : a->on) {
                if (r.verb != "ModelSwap" || r.args.empty() || r.event_head != "Upgrade") continue;
                const std::size_t dot = r.event.find('.');
                if (dot == std::string::npos) continue;
                const std::size_t end = r.event.rfind('.');
                if (end <= dot || r.event.compare(end, std::string::npos, ".Add") != 0) continue;
                out.emplace_back(r.event.substr(dot + 1, end - dot - 1), r.args[0]);
            }
        }
    }
    return model_swaps.emplace(unit_id, std::move(out)).first->second;
}

const std::vector<std::vector<std::string>>& MatchScene::construction_ladder(const MatchContext& ctx,
                                                                             const std::string& catalog_id) {
    auto it = construction_ladders.find(catalog_id);
    if (it != construction_ladders.end()) return it->second;
    std::vector<std::vector<std::string>> ladder;
    if (ctx.cat && !catalog_id.empty())
        ladder = ctx.cat->actor_progress_stages(ctx.cat->progress_actor_for_build(ctx.cat->build_ability_of(catalog_id)));
    return construction_ladders.emplace(catalog_id, std::move(ladder)).first->second;
}

static formats::Model flat_ground_quad(float extent, std::uint32_t divs, const std::vector<float>& heights) {
    const std::uint32_t n = divs + 1;
    const float half = extent * 0.5f, step = extent / float(divs);
    formats::Model m;
    m.vertex_count = n * n;
    m.stride = 0;
    float zmin = 1e30f, zmax = -1e30f;
    for (std::uint32_t y = 0; y < n; ++y)
        for (std::uint32_t x = 0; x < n; ++x) {
            const float wz = heights.size() == std::size_t(n) * n ? heights[std::size_t(y) * n + x] : 0.0f;
            m.positions.push_back(-half + float(x) * step);
            m.positions.push_back(-half + float(y) * step);
            m.positions.push_back(wz);
            m.uvs.push_back(float(x) / float(divs));
            m.uvs.push_back(float(y) / float(divs));
            zmin = std::min(zmin, wz);
            zmax = std::max(zmax, wz);
        }
    for (std::uint32_t y = 0; y < divs; ++y)
        for (std::uint32_t x = 0; x < divs; ++x) {
            const std::uint16_t i0 = std::uint16_t(y * n + x), i1 = std::uint16_t(y * n + x + 1);
            const std::uint16_t i2 = std::uint16_t((y + 1) * n + x + 1), i3 = std::uint16_t((y + 1) * n + x);
            for (std::uint16_t i : {i0, i1, i2, i0, i2, i3}) m.indices.push_back(i);
        }
    formats::M3Region r;
    r.num_vertices = m.vertex_count;
    r.num_indices = std::uint32_t(m.indices.size());
    m.regions.push_back(r);
    m.bounds_min[0] = -half; m.bounds_min[1] = -half; m.bounds_min[2] = zmin;
    m.bounds_max[0] = half; m.bounds_max[1] = half; m.bounds_max[2] = zmax;
    m.bounds_radius = std::sqrt(half * half * 2.0f + std::max(zmax * zmax, zmin * zmin));
    return m;
}

const formats::Model* MatchScene::splat_quad_for(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u) {
    if (auto it = splat_quads.find(u.id); it != splat_quads.end()) return &it->second;
    if (splat_none.count(u.id)) return nullptr;
    const formats::Model* splat = (ctx.models &&
        ctx.store) ? ctx.models->unit_splat(*ctx.store, u.catalog_id) : nullptr;
    if (!splat || splat->materials.empty()) {
        if (ctx.models && ctx.store && ctx.cat && u.player >= 0 && u.speed.raw() == 0 &&
            (u.attributes & sim::kAttrStructure) != 0 &&
            !OMC_ENV_ONCE("OMC_NO_PLAYER_DECAL")) {
            if (const MeleeModels::GroundDecal* gd = ctx.models->unit_ground_decal(*ctx.store, u.catalog_id)) {
                const float fl = std::sqrt(gd->forward[0] * gd->forward[0] + gd->forward[1] * gd->forward[1]);
                if (fl > 1e-6f) {
                    const float ux = float(u.x.to_double()), uy = float(u.y.to_double());
                    formats::PlacedDoodad dd{};
                    dd.rotation = std::atan2(gd->forward[1], gd->forward[0]) + 1.5707963f;
                    const float cr = std::cos(dd.rotation), sr = std::sin(dd.rotation);
                    dd.x = cr * gd->offset[0] - sr * gd->offset[1];
                    dd.y = sr * gd->offset[0] + cr * gd->offset[1];
                    dd.sx = dd.sy = dd.sz = gd->scale;
                    formats::Model only = build_projector_items(std::vector<ProjectorItem>{{&gd->model, dd}}, 0.0f,
                                                                [&](float x, float y) { return camera.ground_z_at(ctx,
                                                                    ux + x, uy + y); });
                    if (only.vertex_count) return &splat_quads.emplace(u.id, std::move(only)).first->second;
                }
            }
        }
        splat_none.insert(u.id);
        return nullptr;
    }
    float extent = 1.0f;
    if (ctx.cat) {
        int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        bool any = false;
        for (const auto& [dx, dy] : ctx.cat->unit_pathing_footprint_offsets(u.catalog_id)) {
            if (!any) { x0 = x1 = dx; y0 = y1 = dy; any = true; }
            x0 = std::min(x0, dx); x1 = std::max(x1, dx);
            y0 = std::min(y0, dy); y1 = std::max(y1, dy);
        }
        if (any) extent = float(std::max(x1 - x0, y1 - y0) + 1);
    }
    if (ctx.models->unit_splat_from_actor(u.catalog_id) && !splat->projectors.empty() &&
        !OMC_ENV_ONCE("OMC_ACTOR_SPLAT_QUAD")) {
        const float ux = float(u.x.to_double()), uy = float(u.y.to_double());
        formats::PlacedDoodad d{};
        d.rotation = (u.attributes & sim::kAttrStructure) ? 0.0f : float(u.facing.to_double());
        d.sx = d.sy = d.sz = 1.0f;
        formats::Model bed = build_projector_items(std::vector<ProjectorItem>{{splat, d}}, 100.0f,
                                                   [&](float x, float y) { return camera.ground_z_at(ctx, ux + x,
                                                       uy + y); });
        if (bed.vertex_count) return &splat_quads.emplace(u.id, std::move(bed)).first->second;
        splat_none.insert(u.id);
        return nullptr;
    }
    static const bool kPadFootprint = std::getenv("OMC_SPLAT_PAD_FOOTPRINT") != nullptr;
    const bool burrow_ring = (u.id & 0x80000000u) != 0 && !OMC_ENV_ONCE("OMC_BURROW_RING_FOOTPRINT");
    if (!kPadFootprint && ctx.cat && u.player >= 0 && ((u.speed.raw() == 0 &&
        (u.attributes & sim::kAttrStructure) != 0) || burrow_ring) && !splat->projectors.empty()) {
        const formats::M3Projector& pj = splat->projectors.front();
        if (pj.x_right - pj.x_left > 0.05f && pj.y_back - pj.y_front > 0.05f) {
            const float ux = float(u.x.to_double()), uy = float(u.y.to_double());
            static const float kRotAdd = std::getenv("OMC_SPLAT_PAD_ROT_ADD") ? float(std::atof(std::getenv("OMC_SPLAT_PAD_ROT_ADD"))) * 0.01745329252f : 0.0f;
            formats::PlacedDoodad d{};
            d.rotation = float(ctx.cat->unit_facing_radians(u.catalog_id)) + 1.5707963f + kRotAdd;
            d.sx = d.sy = d.sz = ctx.models->unit_splat_scale(u.catalog_id);
            std::vector<ProjectorItem> items{{splat, d}};
            static const bool kNoDecal = std::getenv("OMC_NO_PLAYER_DECAL") != nullptr;
            if (const MeleeModels::GroundDecal* gd = kNoDecal
                ? nullptr : ctx.models->unit_ground_decal(*ctx.store, u.catalog_id)) {
                const float fl = std::sqrt(gd->forward[0] * gd->forward[0] + gd->forward[1] * gd->forward[1]);
                if (fl > 1e-6f) {
                    formats::PlacedDoodad dd{};
                    dd.rotation = std::atan2(gd->forward[1], gd->forward[0]) + 1.5707963f;
                    const float cr = std::cos(dd.rotation), sr = std::sin(dd.rotation);
                    dd.x = cr * gd->offset[0] - sr * gd->offset[1];
                    dd.y = sr * gd->offset[0] + cr * gd->offset[1];
                    dd.sx = dd.sy = dd.sz = gd->scale;
                    items.push_back({&gd->model, dd});
                }
            }
            formats::Model pad = build_projector_items(items, 0.0f,
                                                       [&](float x, float y) { return camera.ground_z_at(ctx, ux + x,
                                                           uy + y); });
            if (OMC_ENV_ONCE("OMC_SPLAT_TRACE"))
                for (std::size_t ri = 0; ri < pad.regions.size(); ++ri) {
                    const formats::M3Region& rg = pad.regions[ri];
                    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                    for (std::uint32_t v = rg.first_vertex; v < rg.first_vertex + rg.num_vertices; ++v)
                        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], pad.positions[v * 3 + a]); hi[a] = std::max(hi[a], pad.positions[v * 3 + a]); }
                    std::uint32_t imax = 0;
                    for (std::uint32_t k = rg.first_index; k < rg.first_index + rg.num_indices; ++k) imax = std::max<std::uint32_t>(imax, pad.indices[k]);
                    std::fprintf(stderr, "[splatreg] %s region %zu material '%s' verts %u+%u indices %u+%u (max index %u) x[%.2f,%.2f] y[%.2f,%.2f] z[%.2f,%.2f]\n", u.catalog_id.c_str(), ri,
                                 pad.region_material[ri] >= 0 ? pad.materials[std::size_t(pad.region_material[ri])].name.c_str() : "-", rg.first_vertex, rg.num_vertices, rg.first_index, rg.num_indices, imax,
                                 double(lo[0]), double(hi[0]), double(lo[1]), double(hi[1]), double(lo[2]), double(hi[2]));
                    if (pad.region_material[ri] >= 0) {
                        const formats::M3Material& mt = pad.materials[std::size_t(pad.region_material[ri])];
                        std::fprintf(stderr, "[splatreg]   flags 0x%08x blend %u\n", mt.flags, unsigned(mt.blend_mode));
                        for (const formats::M3Layer& L : mt.layers)
                            std::fprintf(stderr, "[splatreg]   layer %s '%s' w36 0x%x w40 0x%x w44 %u mult %.3f (id %u) add %.3f (id %u) uvoff %.3f,%.3f (id %u) uvang %.3f,%.3f,%.3f (id %u) tile %.3f,%.3f (id %u)\n", L.usage.c_str(),
                                         L.image_path.c_str(), L.word36, L.word40, L.word44, double(L.anim.bright_mult), L.anim.bright_mult_id, double(L.anim.midtone_offset), L.anim.midtone_id,
                                         double(L.anim.uv_offset[0]), double(L.anim.uv_offset[1]), L.anim.uv_offset_id, double(L.anim.uv_angle[0]), double(L.anim.uv_angle[1]), double(L.anim.uv_angle[2]),
                                         L.anim.uv_angle_id, double(L.anim.uv_tiling[0]), double(L.anim.uv_tiling[1]), L.anim.uv_tiling_id);
                    }
                }
            if (pad.vertex_count) return &splat_quads.emplace(u.id, std::move(pad)).first->second;
        }
    }
    if (!splat->projectors.empty()) {
        const formats::M3Projector& pj = splat->projectors.front();
        const float pw = pj.x_right - pj.x_left, pl = pj.y_back - pj.y_front;
        if (OMC_ENV_ONCE("OMC_SPLAT_TRACE"))
            std::fprintf(stderr, "[splat] %s projector type %u x[%.2f,%.2f] y[%.2f,%.2f] z[%.2f,%.2f] footprint extent %.2f\n", u.catalog_id.c_str(), pj.type,
                         double(pj.x_left), double(pj.x_right), double(pj.y_front), double(pj.y_back), double(pj.z_bottom), double(pj.z_top), double(extent));
        if (pw > 0.05f && pl > 0.05f && (u.player < 0 || OMC_ENV_ONCE("OMC_SPLAT_PROJ_BOX")) && !OMC_ENV_ONCE("OMC_SPLAT_FOOTPRINT_BOX")) extent = std::max(pw, pl);
    }
    const std::uint32_t divs = 4;
    const float cx = float(u.x.to_double()), cy = float(u.y.to_double());
    std::vector<float> heights((divs + 1) * (divs + 1), 0.0f);
    for (std::uint32_t r = 0; r <= divs; ++r)
        for (std::uint32_t c = 0; c <= divs; ++c) {
            const float lx = -extent * 0.5f + extent * float(c) / float(divs);
            const float ly = -extent * 0.5f + extent * float(r) / float(divs);
            heights[r * (divs + 1) + c] = camera.ground_z_at(ctx, cx + lx, cy + ly);
        }
    formats::Model quad = flat_ground_quad(extent, divs, heights);
    quad.materials = splat->materials;
    for (formats::M3Material& mat : quad.materials) {
        bool has_diffuse = false;
        const formats::M3Layer* mask = nullptr;
        for (const formats::M3Layer& L : mat.layers) {
            if (L.usage == "Diffuse") has_diffuse = true;
            if (L.usage == "AlphaMask") mask = &L;
        }
        if (!has_diffuse) {
            formats::M3Layer d;
            d.usage = "Diffuse";
            d.inline_w = d.inline_h = 1;
            const float* col = mask ? mask->anim.color : nullptr;
            static const bool kColourOld = std::getenv("OMC_SPLAT_MASK_COLOUR_OLD") != nullptr;
            const int r = kColourOld ? 0 : 2, b = kColourOld ? 2 : 0;
            d.inline_rgba = {std::uint8_t((col ? col[r] : 0.0f) * 255.0f), std::uint8_t((col ? col[1] : 0.0f) * 255.0f),
                             std::uint8_t((col ? col[b] : 0.0f) * 255.0f), 255};
            mat.layers.insert(mat.layers.begin(), std::move(d));
        }
    }
    quad.material_refs.assign(1, formats::M3MaterialRef{1, 0});
    quad.region_material.assign(quad.regions.size(), 0);
    return &splat_quads.emplace(u.id, std::move(quad)).first->second;
}

std::string MatchScene::power_visual_actor(const MatchContext& ctx, const std::string& unit_id) const {
    static const bool kOld = std::getenv("OMC_WARPIN_PRESENT_OLD") != nullptr;
    if (kOld || !ctx.cat || unit_id.empty()) return "PowerVisual";
    if (auto it = power_visual_cache.find(unit_id); it != power_visual_cache.end()) return it->second;
    std::string found;
    for (const std::string& beh : ctx.cat->array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty() || !found.empty()) continue;
        const data::Catalog::Entry* e = ctx.cat->find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorPowerSource") continue;
        const std::string create = "Behavior." + beh + ".Create";
        for (const std::string& pid : ctx.cat->ids("CActorPower")) {
            bool hit = false;
            std::string visual;
            for (const core::XmlNode& n : ctx.cat->resolved("CActorPower", pid)) {
                if (n.name == "On") {
                    const std::string terms = n.attr_or("Terms", "");
                    const bool low_model = !render::quality_terms_old() && render::render_quality().model_level == 0;
                    const bool wants_low = terms.find("Option Model Low") != std::string::npos && terms.find("!Option Model Low") == std::string::npos;
                    if (terms.compare(0, create.size(), create) == 0 &&
                        (low_model ? wants_low
                                   : (terms.find("Option Model Low") == std::string::npos || terms.find("!Option Model Low") != std::string::npos)))
                        hit = true;
                } else if (n.name == "VisualArray") {
                    const std::string v = n.attr_or("value", "");
                    if (!v.empty()) visual = v;
                }
            }
            if (hit && !visual.empty()) { found = visual; break; }
        }
    }
    if (found.empty()) found = "PowerVisual";
    power_visual_cache.emplace(unit_id, found);
    return found;
}

const formats::Model* MatchScene::power_quad_for(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_WARPIN_PRESENT_OLD") != nullptr;
    const std::array<float, 2> at = {float(u.x.to_double()), float(u.y.to_double())};
    if (auto it = power_quads.find(u.id); it != power_quads.end()) {
        auto pa = power_quad_at.find(u.id);
        if (kOld || pa == power_quad_at.end() || pa->second == at) return &it->second;
        power_quads.erase(it);
    }
    if (power_quad_none.count(u.id)) return nullptr;
    const std::string visual = power_visual_actor(ctx, u.catalog_id);
    const formats::Model* splat = (ctx.models && ctx.store) ? ctx.models->actor_splat(*ctx.store, visual) : nullptr;
    if (!splat || splat->materials.empty() || u.power_radius.raw() <= 0) {
        power_quad_none.insert(u.id);
        return nullptr;
    }
    power_quad_at[u.id] = at;
    float scale = 1.0f;
    if (ctx.cat)
        if (auto sm = ctx.cat->scalar("CModel", ctx.cat->scalar("CActorSplat", visual, "Model").value_or(visual),
            "ScaleMax"); sm && !sm->empty()) {
            const double v = std::strtod(sm->c_str(), nullptr);
            if (v > 0.0) scale = float(v);
        }
    const float extent = 2.0f * float(u.power_radius.to_double()) * scale;
    const std::uint32_t divs = 8;
    const float cx = float(u.x.to_double()), cy = float(u.y.to_double());
    std::vector<float> heights((divs + 1) * (divs + 1), 0.0f);
    for (std::uint32_t r = 0; r <= divs; ++r)
        for (std::uint32_t c = 0; c <= divs; ++c) {
            const float lx = -extent * 0.5f + extent * float(c) / float(divs);
            const float ly = -extent * 0.5f + extent * float(r) / float(divs);
            heights[r * (divs + 1) + c] = camera.ground_z_at(ctx, cx + lx, cy + ly);
        }
    formats::Model quad = flat_ground_quad(extent, divs, heights);
    quad.materials = splat->materials;
    quad.material_refs.assign(1, formats::M3MaterialRef{1, 0});
    quad.region_material.assign(quad.regions.size(), 0);
    return &power_quads.emplace(u.id, std::move(quad)).first->second;
}

bool MatchScene::advance_corpse(Corpse& c, float dt_ms, bool dead_phase) {
    c.time_ms += dt_ms;
    if (c.time_ms < c.length_ms) return true;
    if (c.dead) {
        if (c.hold || c.length_ms <= 0.0f) c.time_ms = c.length_ms > 0.0f ? c.length_ms : 0.0f;
        else render::turn_clip(c.time_ms, c.length_ms, c.turns);
        return true;
    }
    if (!dead_phase || !c.model) return false;
    const int dead = render::select_sequence(*c.model, {"Dead"}, 0);
    if (dead < 0 || std::size_t(dead) >= c.model->sequences.size()) return false;
    const formats::M3Sequence& s = c.model->sequences[std::size_t(dead)];
    c.dead = true;
    c.seq = dead;
    c.time_ms = render::into_next_clip(c.time_ms, c.length_ms);
    c.length_ms = float(s.length_ms());
    c.hold = (s.flags & 0x1u) != 0;
    c.time_ms = std::min(c.time_ms, c.length_ms);
    return true;
}

static bool teen_safe(const data::Catalog& cat, const std::string& actor_model) {
    const std::string id = cat.scalar("CActorModel", actor_model, "Model").value_or(actor_model);
    bool on = false;
    const auto take = [&on](const auto& nodes) {
        for (const core::XmlNode& n : nodes)
            if (n.attr_or("index", "") == "TeenSafe") on = n.attr_or("value", "") == "1";
    };
    if (const data::Catalog::Entry* e = cat.find("CModel", id))
        if (const std::vector<core::XmlNode>* base = cat.tag_default_nodes(e->tag)) take(*base);
    take(cat.resolved("CModel", id));
    return on;
}

static const data::ActorDeath* teen_death(const MatchContext& ctx, const data::CActorUnit& actor, const data::ActorDeath* row) {
    static const bool on = std::getenv("OMC_TEEN_SAFE") != nullptr;
    if (!on || !player_options().teen || !ctx.cat || !row || row->model_link.empty() || teen_safe(*ctx.cat, row->model_link)) return row;
    for (const data::ActorDeath& d : actor.death_array)
        if (d.index == "Normal" || d.index.empty()) return !d.model_link.empty() && teen_safe(*ctx.cat, d.model_link) ? &d : nullptr;
    return nullptr;
}

void MatchScene::spawn_corpse(const MatchContext& ctx, const CameraRig& camera, const MeleeLayout& layout,
                              MatchSound& sound, const sim::Unit& u) {
    const formats::Model* model = nullptr;
    std::vector<std::string> props = {"Death"};
    if (actors && !u.catalog_id.empty()) {
        if (const data::CActorUnit* actor = actors->actor_for_unit(u.catalog_id)) {
            const data::ActorDeath* row = nullptr;
            const std::string want = sim::death_name_of(u.death_code);
            static const bool kUnderConstructionOld = std::getenv("OMC_DEATH_UNDER_CONSTRUCTION_OLD") != nullptr;
            const bool building = u.constructing || (u.id < constructing_seen.size() && constructing_seen[u.id] != 0);
            if (!kUnderConstructionOld && building)
                for (const data::ActorDeath& d : actor->death_array)
                    if (d.index == "UnderConstruction") { row = &d; break; }
            const bool plain_death = player_options().teen && ctx.cat && ctx.cat->unit_race_index(u.catalog_id) == 0;
            if (!row && u.death_code != 0 && !plain_death)
                for (const data::ActorDeath& d : actor->death_array)
                    if (d.index == want) { row = &d; break; }
            if (!row)
                for (const data::ActorDeath& d : actor->death_array)
                    if (d.index == "Normal" || d.index.empty()) { row = &d; break; }
            if (!row && !actor->death_array.empty()) row = &actor->death_array.front();
            static const bool kCustomOld = std::getenv("OMC_DEATH_CUSTOM_OLD") != nullptr;
            static const bool kCustomizeOld = std::getenv("OMC_DEATH_CUSTOMIZE_OLD") != nullptr;
            data::ActorDeath empty_row;
            if (!kCustomizeOld && ctx.cat) {
                if (!halluc_look_resolved) {
                    halluc_look_resolved = true;
                    halluc_look = ctx.cat->hallucination_look();
                    if (halluc_look) halluc_tag = behavior_id_hash(halluc_look->behavior);
                }
                DeathCustomizeLook look;
                if (halluc_look)
                    for (const sim::BehaviorInstance& b : u.behaviors)
                        if (b.src == halluc_tag || b.present_src == halluc_tag) { look.illusion = true; break; }
                look.variation = u.id < driver.actors.size() ? driver.actors[u.id].model_variation : -1;
                look.cache = &death_validators;
                const std::map<std::string, int>* status = u.id < driver.actors.size()
                    ? &driver.actors[u.id].status : nullptr;
                const std::string custom = death_customize(
                    *ctx.cat, answer_death_filters(*ctx.cat, actor->on, ctx.world, u.id, u.id < driver.actors.size()
                        ? &driver.actors[u.id] : nullptr, death_validators), ctx.world, u.id,
                    status, look);
                if (!custom.empty())
                    for (const data::ActorDeath& d : actor->death_customs)
                        if (d.index == custom) {
                            empty_row = d;
                            if (row) {
                                if (empty_row.model_link.empty()) empty_row.model_link = row->model_link;
                                if (empty_row.sound_link.empty()) empty_row.sound_link = row->sound_link;
                                if (empty_row.anim_props.empty()) empty_row.anim_props = row->anim_props;
                            }
                            row = &empty_row;
                            break;
                        }
            } else if (!kCustomOld && u.cargo_space > 0 && ctx.world.cargo_used(u.id) == 0)
                for (const data::ActorDeath& d : actor->death_customs)
                    if (d.index == "Empty" && !d.model_link.empty()) {
                        empty_row = d;
                        if (row) empty_row.anim_props = row->anim_props;
                        row = &empty_row;
                        break;
                    }
            if (const data::ActorDeath* asked = std::exchange(row, teen_death(ctx, *actor, row)); asked && !row)
                return asked->sound_link.empty() ? void() : void(sound.play(asked->sound_link));
            if (row) {
                if (!row->anim_props.empty()) {
                    props.clear();
                    std::string tok;
                    for (char ch : row->anim_props) {
                        if (ch == ',' || ch == ' ') { if (!tok.empty()) props.push_back(tok); tok.clear(); }
                        else tok.push_back(ch);
                    }
                    if (!tok.empty()) props.push_back(tok);
                    if (props.empty()) props.push_back("Death");
                }
                if (ctx.models && ctx.store && !row->model_link.empty()) {
                    static const bool kVarById = std::getenv("OMC_UNIT_VARIATION_BY_ID") != nullptr;
                    const int authored_var = (!kVarById &&
                        u.id < layout.unit_variation.size()) ? layout.unit_variation[u.id] : -1;
                    model = ctx.models->death_model(*ctx.store, row->model_link, authored_var >= 0
                        ? unsigned(authored_var) : unsigned(u.id));
                }
                if (!row->sound_link.empty()) sound.play(row->sound_link);
            }
        }
    }
    const bool own_model = !model;
    if (!model && u.id < driver.actors.size()) model = driver.actors[u.id].model;
    int seq = model ? render::select_sequence(*model, props, u.id) : -1;
    if (model && seq < 0 && props != std::vector<std::string>{"Death"}) seq = render::select_sequence(*model, {"Death"}, u.id);
    if (OMC_ENV_ONCE("OMC_CORPSE_TRACE"))
        std::fprintf(stderr,
            "[corpse] tick %d at (%.1f, %.1f) %s death '%s' -> %s model (%u verts, %zu emitters), clip %d '%s'\n",
                ctx.world.tick(), u.x.to_double(), u.y.to_double(), u.catalog_id.c_str(),
                    sim::death_name_of(u.death_code),
                     model ? (own_model ? "its own" : "the death row's") : "NO", model ? model->vertex_count : 0u, model ? model->particles.size() : std::size_t(0), seq,
                     model && seq >= 0 && std::size_t(seq) < model->sequences.size() ? model->sequences[std::size_t(seq)].name.c_str() : "-");
    if (!model) return;
    if (seq < 0 || std::size_t(seq) >= model->sequences.size()) return;
    Corpse c;
    c.model = model;
    c.seq = seq;
    c.length_ms = float(model->sequences[std::size_t(seq)].length_ms());
    if (c.length_ms <= 0.0f) return;
    c.x = float(u.x.to_double());
    c.y = float(u.y.to_double());
    c.z = ctx.cat ? ctx.cat->unit_display_height(u.catalog_id) : 0.0f;
    static const bool kCorpseAtZero = std::getenv("OMC_CORPSE_AT_ZERO") != nullptr;
    if (!kCorpseAtZero) c.z += camera.ground_z_at(ctx, c.x, c.y);
    c.scale = unit_draw_scale(ctx.cat, u.catalog_id);
    c.player = u.player;
    c.fog_visibility = u.fog_visibility;
    static const bool kUnturned = std::getenv("OMC_CORPSE_UNTURNED") != nullptr;
    if (!kUnturned && u.id < driver.actors.size()) c.orient = driver.actors[u.id].orient();
    corpses.push_back(c);
    static const bool kDeathSplatOld = std::getenv("OMC_DEATH_SPLAT_OLD") != nullptr;
    if (kDeathSplatOld || model->projectors.empty() || !render::kept_of_quarters(splats_asked++, render::render_quality().effect_quarters())) return;
    DeathSplat ds;
    bool any = false;
    for (const formats::M3Projector& pj : model->projectors)
        if (pj.type == 1 && pj.life_hold + pj.life_decay > 0.0f) {
            ds.attack_ms = std::max(ds.attack_ms, pj.life_attack * 1000.0f);
            ds.hold_ms = std::max(ds.hold_ms, pj.life_hold * 1000.0f);
            ds.decay_ms = std::max(ds.decay_ms, pj.life_decay * 1000.0f);
            any = true;
        }
    if (!any) return;
    formats::PlacedDoodad d{};
    d.rotation = float(u.facing.to_double());
    d.sx = c.scale[0];
    d.sy = c.scale[1];
    d.sz = c.scale[2];
    const float cx = c.x, cy = c.y;
    ds.mesh = build_projector_items(std::vector<ProjectorItem>{{model, d}}, 0.0f, [&](float x,
        float y) { return camera.ground_z_at(ctx, cx + x, cy + y); });
    if (!ds.mesh.vertex_count) return;
    static const bool kSplatAnimOld = std::getenv("OMC_SPLAT_LAYER_ANIM_OLD") != nullptr;
    if (!kSplatAnimOld && keep_layer_anims(ds.mesh, *model, seq)) {
        ds.seq = 0;
        ds.length_ms = c.length_ms;
    }
    ds.x = c.x;
    ds.y = c.y;
    ds.player = c.player;
    ds.fog_visibility = c.fog_visibility;
    static const bool kSplatKeyOld = std::getenv("OMC_SPLAT_MESH_KEY_OLD") != nullptr;
    static std::uint64_t next_splat_key = std::uint64_t(1) << 48;
    if (!kSplatKeyOld) ds.mesh_key = ++next_splat_key;
    death_splats.push_back(std::move(ds));
    const std::size_t most = render::render_quality().decal_limit();
    if (death_splats.size() > most) death_splats.erase(death_splats.begin(), death_splats.end() - std::ptrdiff_t(most));
}

float MatchScene::DeathSplat::opacity() const {
    if (attack_ms > 0.0f && age_ms < attack_ms) return age_ms / attack_ms;
    const float after = age_ms - attack_ms - hold_ms;
    if (after <= 0.0f) return 1.0f;
    if (decay_ms <= 0.0f) return 0.0f;
    return std::max(0.0f, 1.0f - after / decay_ms);
}

const render::ActorRules* MatchScene::rules_for(const std::string& catalog_id) {
    if (!actors || catalog_id.empty()) return nullptr;
    auto it = rules.find(catalog_id);
    if (it != rules.end()) return it->second.valid ? &it->second : nullptr;
    const data::CActorUnit* actor = actors->actor_for_unit(catalog_id);
    if (!actor) {
        rules.emplace(catalog_id, render::ActorRules{});
        return nullptr;
    }
    it = rules.emplace(catalog_id, render::ActorRules::from_actor(*actor)).first;
    return it->second.valid ? &it->second : nullptr;
}

float MatchScene::display_height(const MatchContext& ctx, const std::string& id, bool flying_variant) {
    std::unordered_map<std::string, float>& cache = flying_variant ? flying_height_cache : display_h_cache;
    auto hit = cache.find(id);
    if (hit == cache.end())
        hit = cache.emplace(id, ctx.cat->unit_display_height(flying_variant ? id + "Flying" : id)).first;
    return hit->second;
}

float MatchScene::lift_air_height(const sim::Unit& u) {
    static const bool kLiftHeightOld = std::getenv("OMC_LIFT_HEIGHT_OLD") != nullptr;
    if (kLiftHeightOld || u.lift_h.raw() <= 0 || !(u.flying || u.lift_ramp.raw() > 0)) return -1.0f;
    const float ramp = float(u.lift_ramp.to_double());
    float h = float(u.lift_h.to_double()) * ramp;
    static const bool kBobOld = std::getenv("OMC_LIFT_BOB_OLD") != nullptr;
    if (!kBobOld) {
        constexpr float kBobAmp = 0.1213f;
        constexpr float kBobPeriod = 53.4f / 16.0f;
        const float bob = kBobAmp * std::sin(6.2831853f * float(u.lift_hold_t.to_double()) / kBobPeriod);
        h += u.lift_held ? bob : bob * ramp;
    }
    return std::max(h, 0.0f);
}

bool MatchScene::unit_attach_world(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u,
                                   const char* first, const char* second, float out[3], bool scaled) {
    out[0] = float(u.x.to_double());
    out[1] = float(u.y.to_double());
    out[2] = (u.flying ? camera.air_z_at(ctx, out[0], out[1]) : camera.ground_z_at(ctx, out[0], out[1]));
    if (ctx.cat) {
        float h = display_height(ctx, u.catalog_id, false);
        if (u.flying && h <= 0.0f) h = display_height(ctx, u.catalog_id, true);
        if (h > 0.0f) out[2] = camera.air_z_at(ctx, out[0], out[1]) + h;
        const float lh = lift_air_height(u);
        if (lh >= 0.0f) out[2] = camera.ground_z_at(ctx, out[0], out[1]) + lh;
    }
    if (floor_height) out[2] += floor_height(u, out[0], out[1]);
    if (u.id >= driver.actors.size()) return false;
    render::ActorInstance& a = driver.actors[u.id];
    const int seq = a.model ? a.current_sequence() : -1;
    if (seq < 0) return false;
    render::Mat4 att;
    if (!(first && render::attachment_transform(*a.model, first, std::uint32_t(seq), a.current_time(), att)) &&
        !(second && render::attachment_transform(*a.model, second, std::uint32_t(seq), a.current_time(), att)))
        return false;
    static const bool kAttachScaleOld = std::getenv("OMC_ATTACH_SCALE_OLD") != nullptr;
    float ax = att.m[12], ay = att.m[13], az = att.m[14];
    if (scaled && !kAttachScaleOld) {
        const std::array<float, 3> ds = unit_draw_scale(ctx.cat, u.catalog_id);
        ax *= ds[0];
        ay *= ds[1];
        az *= ds[2];
    }
    const float c = std::cos(a.facing + 1.5707963f), s = std::sin(a.facing + 1.5707963f);
    out[0] += ax * c - ay * s;
    out[1] += ax * s + ay * c;
    out[2] += az;
    return true;
}

void MatchScene::place_launch_fx(const MatchContext& ctx, const CameraRig& camera, float accum_ms,
                                 const sim::Unit& shooter, ImpactFx& fx) {
    fx.x = float(shooter.x.to_double());
    fx.y = float(shooter.y.to_double());
    static const bool kFlashStepOld = std::getenv("OMC_FLASH_STEP_OLD") != nullptr;
    if (!kFlashStepOld) {
        const float tick_ms = (1000.0f / float(sim::World::kTicksPerSecond)) / float(ctx.clock.multiplier(ctx.clock.speed()));
        const std::array<float, 2> at = draw_position(prev_pos, curr_pos, shooter.id, tick_fraction(accum_ms,
            tick_ms), fx.x, fx.y);
        fx.x = at[0];
        fx.y = at[1];
    }
    fx.z = camera.ground_z_at(ctx, fx.x, fx.y);
    if (shooter.flying && ctx.cat) fx.z += ctx.cat->unit_display_height(shooter.catalog_id);
    if (shooter.id >= driver.actors.size()) return;
    render::ActorInstance& sa = driver.actors[shooter.id];
    render::Mat4 latt;
    const int sseq = sa.model ? sa.current_sequence() : -1;
    if (sseq >= 0 && (render::attachment_transform(*sa.model, "Ref_Weapon", std::uint32_t(sseq), sa.current_time(), latt) ||
                      render::attachment_transform(*sa.model, "Ref_Center", std::uint32_t(sseq), sa.current_time(), latt))) {
        const float c = std::cos(sa.facing + 1.5707963f), s = std::sin(sa.facing + 1.5707963f);
        fx.x += latt.m[12] * c - latt.m[13] * s;
        fx.y += latt.m[12] * s + latt.m[13] * c;
        fx.z += latt.m[14];
    }
    fx.yaw = sa.facing;
}

void MatchScene::beam_refresh(const MatchContext& ctx, std::uint32_t attacker, std::uint32_t target,
                              std::uint8_t slot, const std::string& key,
                             bool heal, float keep_ms) {
    if (!ctx.models || !ctx.store || attacker >= ctx.world.units().size()) return;
    for (BeamFx& b : beams)
        if (b.attacker == attacker && b.slot == slot && b.heal == heal && b.phase < 2) {
            b.idle_ms = 0.0f;
            if (b.continuous) { b.target = target; return; }
            if (b.target == target) return;
        }
    const MeleeModels::BeamModel bm = heal
        ? ctx.models->actor_beam_model(*ctx.store, key) : ctx.models->beam_model(*ctx.store, key);
    if (!bm.model) return;
    BeamFx b;
    b.model = bm.model;
    b.attacker = attacker;
    b.target = target;
    b.slot = slot;
    b.heal = heal;
    b.continuous = bm.continuous;
    b.scale = bm.scale;
    b.keep_ms = keep_ms;
    b.seq[0] = render::select_sequence(*bm.model, {"Birth"}, attacker);
    b.seq[1] = render::select_sequence(*bm.model, {"Stand"}, attacker);
    b.seq[2] = render::select_sequence(*bm.model, {"Death"}, attacker);
    if (b.seq[1] < 0) b.seq[1] = b.seq[0] >= 0 ? b.seq[0] : (bm.model->sequences.empty() ? -1 : 0);
    b.phase = b.seq[0] >= 0 ? 0 : 1;
    for (std::size_t i = 0; i < bm.model->bones.size(); ++i)
        if (bm.model->bones[i].name == "Attacher") { b.beam_bone = int(i); break; }
    b.player = ctx.world.units()[attacker].player;
    if (beams.size() < 256) beams.push_back(b);
}

bool MatchScene::cloak_enemy_drawn(const MatchContext& ctx, const sim::Unit& u) const {
    static const bool kOld = std::getenv("OMC_CLOAK_ENEMY_OLD") != nullptr;
    if (kOld || !ctx.cat || u.burrowed || !u.cloaked_effective()) return false;
    if (cloak_enemy_look < 0) {
        const auto enemy = ctx.cat->cloak_transition("None", "Enemy");
        const auto detected = ctx.cat->cloak_transition("None", "Detected");
        if (!enemy || enemy->loop.empty() || ctx.cat->actor_cloak_model().empty())
            cloak_enemy_look = 0;
        else
            cloak_enemy_look = (!detected || detected->loop != enemy->loop) ? 1 : 2;
    }
    return cloak_enemy_look > 0;
}

void MatchScene::bind_cloak_look(const MatchContext& ctx) {
    if (cloak_look_bound == 1 || cloak_look_bound == -1 || !ctx.cat) return;
    if (cloak_look_bound == 0) {
        static const bool kEnterOld = std::getenv("OMC_CLOAK_TRANSITION_OLD") != nullptr;
        const data::Catalog* cat = ctx.cat;
        cloak_tx.bind(
            &cloak_look,
            [cat](render::CloakView from, render::CloakView to, std::string& enter, std::string& loop) {
                const auto t = cat->cloak_transition(render::cloak_view_name(from), render::cloak_view_name(to));
                if (!t) return false;
                enter = t->enter;
                loop = t->loop;
                return true;
            },
            !kEnterOld);
        cloak_look_bound = 2;
    }
    if (!ctx.models || !ctx.store) return;
    cloak_look_bound = -1;
    const std::string id = ctx.cat->actor_cloak_model();
    const formats::Model* m = id.empty() ? nullptr : ctx.models->cmodel(*ctx.store, id);
    casc::Storage* store = ctx.store;
    auto load_mask = [store](const std::string& path) {
        std::vector<float> hist;
        static const char* kRoots[] = {"mods/core.sc2mod/base.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/",
                                       "mods/swarm.sc2mod/base.sc2assets/", "mods/void.sc2mod/base.sc2assets/", ""};
        for (const char* root : kRoots) {
            try {
                const std::vector<std::uint8_t> bytes = store->read_by_name(std::string(root) + path);
                formats::DdsInfo info;
                const std::vector<std::uint8_t> rgba = formats::dds_decode_rgba(bytes, info);
                if (rgba.size() < 4 || !info.width || !info.height) continue;
                const std::size_t n = rgba.size() / 4;
                std::uint8_t lo[4] = {255, 255, 255, 255}, hi[4] = {0, 0, 0, 0};
                for (std::size_t i = 0; i < n; ++i)
                    for (int k = 0; k < 4; ++k) {
                        lo[k] = std::min(lo[k], rgba[i * 4 + std::size_t(k)]);
                        hi[k] = std::max(hi[k], rgba[i * 4 + std::size_t(k)]);
                    }
                const int ch = (lo[0] == hi[0] && lo[3] != hi[3]) ? 3 : 0;
                hist.assign(256, 0.0f);
                for (std::size_t i = 0; i < n; ++i) hist[rgba[i * 4 + std::size_t(ch)]] += 1.0f;
                for (float& h : hist) h /= float(n);
                break;
            } catch (...) {
            }
        }
        return hist;
    };
    if (m && cloak_look.bind(m, load_mask)) cloak_look_bound = 1;
}

bool MatchScene::model_can_wait(const MatchContext& ctx, const CameraRig& camera, bool story_view,
                                const std::string& id, float x, float y) const {
    if (id.empty() || !ctx.models || story_view || camera.control.pitch <= 0.7f || ctx.models->model_for(id) ||
        !ctx.models->over_limit()) return false;
    const float reach = std::max(40.0f, camera.control.distance * 1.5f + 12.0f);
    return std::fabs(x - camera.control.focus.x) > reach || std::fabs(y - camera.control.focus.y) > reach;
}

bool MatchScene::impact_volume_point(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& victim,
                                     float from_x, float from_y, std::uint64_t seed, float out[3]) {
    static const bool kOld = std::getenv("OMC_IMPACT_TARGET_VOLUME_OLD") != nullptr;
    if (kOld || victim.id >= driver.actors.size()) return false;
    render::ActorInstance& a = driver.actors[victim.id];
    if (!a.model || a.model->attach_volumes.empty()) return false;
    const int seq = a.current_sequence();
    if (seq < 0) return false;
    const formats::Model& m = *a.model;
    struct Cand {
        std::size_t att;
        const formats::M3AttachVolume* vol;
        float weight;
    };
    std::vector<Cand> cands;
    float total = 0.0f;
    static const bool kQueryOld = std::getenv("OMC_ATTACH_QUERY_OLD") != nullptr;
    std::vector<int> points;
    data::match_attach(m.attachments, "Target", points);
    if (kQueryOld) {
        points.clear();
        for (std::size_t i = 0; i < m.attachments.size(); ++i)
            if (m.attachments[i].name.compare(0, 10, "Ref_Target") == 0) points.push_back(int(i));
    }
    for (const int point : points) {
        const std::size_t i = std::size_t(point);
        for (const formats::M3AttachVolume& v : m.attach_volumes) {
            if (v.bone != m.attachments[i].bone) continue;
            const float r = std::max(v.size[0], 0.01f);
            const float w = v.type == 2 ? r * r * (std::max(v.size[1], 0.0f) + r * 4.0f / 3.0f) : r * r * r * 4.0f / 3.0f;
            cands.push_back({i, &v, w});
            total += w;
            break;
        }
    }
    if (cands.empty() || total <= 0.0f) return false;
    std::uint64_t h = (seed + 1) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    float pick = float(double(h >> 11) / double(1ull << 53)) * total;
    const Cand* c = &cands.back();
    for (const Cand& k : cands) {
        if (pick < k.weight) {
            c = &k;
            break;
        }
        pick -= k.weight;
    }
    render::Mat4 att;
    render::HostPose host;
    host.model = &m;
    host.seq = seq;
    host.time_ms = a.current_time();
    if (!render::point_transform(host, int(c->att), att)) return false;
    const float* vm = c->vol->m;
    const float lx = att.m[0] * vm[12] + att.m[4] * vm[13] + att.m[8] * vm[14] + att.m[12];
    const float ly = att.m[1] * vm[12] + att.m[5] * vm[13] + att.m[9] * vm[14] + att.m[13];
    const float lz = att.m[2] * vm[12] + att.m[6] * vm[13] + att.m[10] * vm[14] + att.m[14];
    float base[3];
    unit_attach_world(ctx, camera, victim, nullptr, nullptr, base);
    const float cs = std::cos(a.facing + 1.5707963f), sn = std::sin(a.facing + 1.5707963f);
    out[0] = base[0] + lx * cs - ly * sn;
    out[1] = base[1] + lx * sn + ly * cs;
    out[2] = base[2] + lz;
    const float dx = from_x - out[0], dy = from_y - out[1];
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d > 1e-4f) {
        out[0] += dx / d * c->vol->size[0];
        out[1] += dy / d * c->vol->size[0];
    }
    return true;
}

const MatchScene::MorphShow* MatchScene::morph_show(const MatchContext& ctx, const OrderRules& order_rules,
                                                    const sim::Unit& u) {
    if (!ctx.cat || !ctx.models || !ctx.store) return nullptr;
    const std::string to = ctx.world.morph_target_id(u.id);
    if (to.empty()) return nullptr;
    const auto ab = order_rules.kept.morph_abil.find(u.id);
    const std::string abil = ab != order_rules.kept.morph_abil.end() ? ab->second : std::string();
    const std::string key = (abil.empty() ? u.catalog_id : abil) + ">" + to;
    auto it = morph_shows.find(key);
    if (it == morph_shows.end()) {
        MorphShow s;
        if (const auto t = ctx.cat->morph_transition(to))
            if (const formats::Model* m = ctx.models->cmodel(*ctx.store, t->model)) {
                const int sq = render::select_sequence(*m, t->props, 0);
                if (sq >= 0 && std::size_t(sq) < m->sequences.size()) {
                    s.model = m;
                    s.seq = sq;
                    s.len_ms = float(m->sequences[std::size_t(sq)].length_ms());
                    if (!abil.empty()) s.delay_s = ctx.cat->morph_actor_section(abil).first;
                }
                if (std::getenv("OMC_MORPH_TRACE"))
                    std::fprintf(stderr, "[morph] transition %s: actor %s model %s clip %d (%.0f ms) delay %.2f s\n", key.c_str(), t->actor.c_str(),
                                 t->model.c_str(), sq, double(s.len_ms), s.delay_s);
            }
        if (!s.model && morph_cocoon_models && abil.empty() && !ctx.cat->merge_ability(u.catalog_id).empty())
            if (const formats::Model* m = ctx.models->ensure(*ctx.store, to)) {
                const int birth = render::select_sequence(*m, {"Birth"}, 0);
                if (birth >= 0 && std::size_t(birth) < m->sequences.size()) {
                    s.model = m;
                    s.seq = birth;
                    s.len_ms = float(m->sequences[std::size_t(birth)].length_ms());
                }
                if (std::getenv("OMC_MORPH_TRACE"))
                    std::fprintf(stderr, "[morph] merge %s: %s birth %d (%.0f ms)\n", key.c_str(), to.c_str(), birth, double(s.len_ms));
            }
        if (!s.model && morph_cocoon_models && !abil.empty())
            if (const auto ms = ctx.cat->morph_spec(abil); ms && ms->chain.size() >= 2 &&
                ms->chain.front() != ms->target)
                if (const formats::Model* m = ctx.models->ensure(*ctx.store, ms->chain.front())) {
                    const int birth = render::select_sequence(*m, {"Birth"}, 0);
                    const int stand = render::select_sequence(*m, {"Stand"}, 0);
                    s.model = m;
                    s.seq = birth >= 0 ? birth : stand;
                    s.len_ms = s.seq >= 0 && std::size_t(s.seq) < m->sequences.size() ? float(m->sequences[std::size_t(s.seq)].length_ms()) : 0.0f;
                    if (birth >= 0 && stand >= 0 && std::size_t(stand) < m->sequences.size()) {
                        s.stand_seq = stand;
                        s.stand_ms = float(m->sequences[std::size_t(stand)].length_ms());
                    }
                    if (std::getenv("OMC_MORPH_TRACE"))
                        std::fprintf(stderr, "[morph] cocoon %s: %s birth %d (%.0f ms) stand %d\n", key.c_str(), ms->chain.front().c_str(), birth,
                                     double(s.len_ms), stand);
                }
        it = morph_shows.emplace(key, s).first;
    }
    return it->second.model ? &it->second : nullptr;
}

}

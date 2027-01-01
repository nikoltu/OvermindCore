#include "match_internal.hpp"

namespace omc::app {

static const std::string& option_model_swap(std::map<std::string, std::string>& cache, const data::ActorCatalog* ac,
    const std::string& unit_id) {
    static const char* const kShaderNames[] = {"Low", "Medium", "High", "Ultra", "Extreme"};
    const std::string level = OMC_ENV_ONCE("OMC_SHADER_OPTION") ? OMC_ENV_ONCE("OMC_SHADER_OPTION")
                              : render::quality_terms_old()      ? "Extreme"
                                                                 : kShaderNames[std::min<int>(4,
                                                                     render::render_quality().shader_level)];
    const std::string cache_key = level + "|" + unit_id;
    auto it = cache.find(cache_key);
    if (it != cache.end()) return it->second;
    std::string out;
    if (ac)
        if (const data::CActorUnit* a = ac->actor_for_unit(unit_id))
            for (const data::ActorRule& r : a->on) {
                if (r.verb != "ModelSwap" || r.args.empty() || r.event_head != "ActorCreation") continue;
                for (const std::string& f : r.filters) {
                    const std::size_t b = f.find_first_not_of(' '), e = f.find_last_not_of(' ');
                    if (b != std::string::npos && f.substr(b, e - b + 1) == "Option Shader " + level) out = r.args[0];
                }
                if (OMC_ENV_ONCE("OMC_SHADER_OPTION_TRACE"))
                    std::fprintf(stderr, "[optswap] %s rule %s | %s -> %s\n", unit_id.c_str(), r.terms.c_str(),
                        r.send.c_str(), out.c_str());
            }
    if (OMC_ENV_ONCE("OMC_SHADER_OPTION_TRACE"))
        std::fprintf(stderr, "[optswap] %s actor %s -> '%s'\n", unit_id.c_str(), (ac &&
            ac->actor_for_unit(unit_id)) ? "found" : "none", out.c_str());
    return cache.emplace(cache_key, std::move(out)).first->second;
}

bool MatchScene::bind_upgraded_model(const MatchContext& ctx, std::size_t id, const sim::Unit& u) {
    bool swapped = false;
    if (u.player >= 0)
        for (const auto& sw : upgrade_model_swaps(u.catalog_id)) {
            if (!ctx.world.has_upgrade(u.player, sw.first)) continue;
            if (const formats::Model* m = ctx.models->cmodel(*ctx.store, sw.second)) {
                driver.set_model(std::uint32_t(id), m);
                swapped = true;
                break;
            }
        }
    return swapped;
}

bool MatchScene::bind_catalog_model(const MatchContext& ctx, std::size_t id, const sim::Unit& u) {
    if (ctx.models->unit_late(*ctx.store, u.catalog_id) || (u.constructing && !ctx.models->build_ready(*ctx.store, u.catalog_id))) {
        driver.set_model(std::uint32_t(id), driver.late_model());
        return true;
    }
    if (u.constructing) {
        if (const formats::Model* bm = ctx.models->ensure_build(*ctx.store, u.catalog_id)) {
            driver.set_model(std::uint32_t(id), bm);
            return true;
        }
    }
    if (bind_upgraded_model(ctx, id, u)) return true;
    if (const std::string& osw = option_model_swap(option_swaps, actors.get(),
        u.catalog_id); !osw.empty())
        if (const formats::Model* m = ctx.models->cmodel(*ctx.store, osw)) {
            driver.set_model(std::uint32_t(id), m);
            return true;
        }
    if (const formats::Model* own = ctx.models->ensure(*ctx.store, u.catalog_id)) {
        driver.set_model(std::uint32_t(id), own);
        return true;
    }
    return false;
}

void MatchScene::bind_new_unit(const MatchContext& ctx, std::size_t id) {
    const Unit& u = ctx.world.unit(std::uint32_t(id));
    if (const render::ActorRules* ar = rules_for(u.catalog_id))
        driver.set_rules(std::uint32_t(id), ar);
    if (u.player < 0) return;
    if (ctx.cat && u.speed.raw() == 0 && (u.attributes & sim::kAttrStructure) != 0)
        driver.set_spawn_facing(std::uint32_t(id), ctx.cat->unit_facing_radians(u.catalog_id));
    if (ctx.models && ctx.store && bind_catalog_model(ctx, id, u)) return;
    if (u.spawn_parent != sim::kNoTarget) {
        driver.set_model(std::uint32_t(id), ctx.models ? ctx.models->model_for(u.catalog_id) : nullptr);
        return;
    }
    const std::vector<const formats::Model*>* tbl;
    const formats::Model* fallback;
    if (u.speed.raw() == 0) { tbl = &spawn_producer_model; fallback = producer_model; }
    else if (u.is_worker)   { tbl = &spawn_worker_model;   fallback = nullptr; }
    else                    { tbl = &spawn_army_model;     fallback = driver.default_model; }
    const formats::Model* m =
        (size_t(u.player) < tbl->size() && (*tbl)[size_t(u.player)]) ? (*tbl)[size_t(u.player)]
                                                                     : fallback;
    driver.set_model(std::uint32_t(id), m);
    if (u.speed.raw() == 0 && (u.attributes & sim::kAttrStructure) != 0)
        driver.set_spawn_facing(std::uint32_t(id), ctx.cat && !u.catalog_id.empty()
                                                        ? ctx.cat->unit_facing_radians(u.catalog_id)
                                                        : kPlacedStructureFacing);
}

void MatchScene::bind_new_units(const MatchContext& ctx) {
    for (std::size_t id = bound_count; id < ctx.world.units().size(); ++id) bind_new_unit(ctx, id);
    bound_count = ctx.world.units().size();
}

void MatchScene::bind_shown_models(const MatchContext& ctx, const CameraRig& camera, bool story_view,
                                   const std::vector<int>& unit_variation) {
    if (!ctx.models || !ctx.store) return;
    const std::size_t n = ctx.world.units().size();
    if (bound_cat.size() < n) bound_cat.resize(n);
    if (bound_building.size() < n) bound_building.resize(n, 0);
    for (std::size_t id = 0; id < n; ++id) {
        const Unit& bu = ctx.world.unit(std::uint32_t(id));
        const std::string& cid = ctx.world.morph_shown_id(std::uint32_t(id));
        const std::uint8_t building = bu.constructing ? 1 : 0;
        if (bound_cat[id] == cid && bound_building[id] == building) continue;
        if (model_can_wait(ctx, camera, story_view, cid, float(bu.x.to_double()),
            float(bu.y.to_double()))) continue;
        static const bool kVarById = std::getenv("OMC_UNIT_VARIATION_BY_ID") != nullptr;
        const int authored_var = (!kVarById && id < unit_variation.size()) ? unit_variation[id] : -1;
        const unsigned pick = authored_var >= 0 ? unsigned(authored_var) : unsigned(id);
        if (!cid.empty() && (ctx.models->unit_late(*ctx.store, cid) || (building && !ctx.models->build_ready(*ctx.store, cid)))) continue;
        if (!cid.empty() && !building && !ctx.models->variation_ready(*ctx.store, cid, pick)) continue;
        bound_cat[id] = cid;
        bound_building[id] = building;
        if (cid.empty()) continue;
        const formats::Model* m = building ? ctx.models->ensure_build(*ctx.store, cid) : nullptr;
        if (!m)
            if (const std::string& osw = option_model_swap(option_swaps, actors.get(),
                cid); !osw.empty()) {
                m = ctx.models->cmodel(*ctx.store, osw);
                if (std::getenv("OMC_SHADER_OPTION_TRACE"))
                    std::fprintf(stderr, "[optswap] unit %zu %s -> %s: %s\n", id, cid.c_str(), osw.c_str(), m
                        ? "bound" : "DID NOT RESOLVE");
            }
        if (!m && !OMC_ENV_ONCE("OMC_NO_UNIT_VARIATIONS"))
            m = ctx.models->ensure_variation(*ctx.store, cid, pick);
        if (!m) m = ctx.models->ensure(*ctx.store, cid);
        if (m) driver.set_model(std::uint32_t(id), m);
    }
}

void MatchScene::bind_swapped_models(const MatchContext& ctx) {
    static const bool kFieldLifeOld = std::getenv("OMC_FIELD_LIFE_OLD") != nullptr;
    if (kFieldLifeOld || !ctx.models || !ctx.store) return;
    for (const Unit& u : ctx.world.units()) {
        if (!u.alive) continue;
        const UnitLook* lk = fx_host.look(u.id);
        if (!lk || lk->bus.bus_model_swap.empty()) continue;
        const formats::Model* m = ctx.models->cmodel(*ctx.store, lk->bus.bus_model_swap);
        if (m &&
            (u.id >= driver.models.size() ||
                driver.models[u.id] != m)) driver.set_model(u.id, m);
    }
}

}

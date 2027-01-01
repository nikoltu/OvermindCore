#include "match_internal.hpp"
#include "omc/rules/behavior_switch.hpp"
#include "omc/rules/upgrade_levels.hpp"
#include "omc/rules/worker_research.hpp"
#include <set>
#include "omc/render/actor_support.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::app {

MatchContext::MatchContext(MeleeGameConfig config)
    : cfg(std::move(config)), match(MatchConfig{cfg.human_player, cfg.seed, cfg.ai_period_ticks, cfg.mission, cfg.human_slots}) {}

static bool holds_its_cells(const sim::Unit& u) {
    if (!u.alive) return false;
    if (u.catalog_id.find("Destructible") != std::string::npos) return true;
    if (u.player < 0 && u.resource_left > 0) return true;
    return u.speed.raw() == 0 && (u.attributes & sim::kAttrStructure) != 0 && u.resource_left <= 0 && !u.is_gas;
}

static void open_ground_under_bodies(sim::World& world) {
    static const bool kOld = std::getenv("OMC_BODY_GROUND_OLD") != nullptr;
    sim::TerrainMap& ground = world.placement();
    if (!kOld && ground.configured())
        for (const sim::Unit& u : world.units()) {
            if (!holds_its_cells(u)) continue;
            int cx = 0, cy = 0;
            ground.to_cell(u.x, u.y, cx, cy);
            for (const auto& [dx, dy] : u.footprint_offsets)
                if (ground.test(cx + int(dx), cy + int(dy), sim::kUnderBody)) ground.set_flag(cx + int(dx), cy + int(dy), sim::kBuildable);
        }
    for (int y = 0; y < ground.height(); ++y)
        for (int x = 0; x < ground.width(); ++x) ground.clear_flag(x, y, sim::kUnderBody);
}

static bool is_path_blocker(const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_BLOCKER_GROUND_OLD") != nullptr;
    return !kOld && u.alive && !holds_its_cells(u) && u.speed.raw() == 0 && !u.flying && u.resource_left <= 0 && !u.is_gas &&
           (u.attributes & sim::kAttrStructure) == 0 && !u.footprint_offsets.empty();
}

static std::vector<std::uint32_t> hand_cells_to_bodies(sim::World& world, const std::vector<std::pair<int, int>>& cells) {
    static const bool kOld = std::getenv("OMC_BODY_CELLS_OLD") != nullptr;
    std::vector<std::uint32_t> blockers;
    if (kOld || cells.empty() || !world.nav().configured()) return blockers;
    const std::set<std::pair<int, int>> closed(cells.begin(), cells.end());
    for (const sim::Unit& u : world.units()) {
        const bool blocker = is_path_blocker(u);
        if (!blocker && !holds_its_cells(u)) continue;
        int cx = 0, cy = 0;
        world.nav().to_cell(u.x, u.y, cx, cy);
        bool held = false;
        for (const auto& [dx, dy] : u.footprint_offsets)
            if (closed.count({cx + int(dx), cy + int(dy)})) {
                world.nav().set_blocked(cx + int(dx), cy + int(dy), false);
                held = true;
            }
        if (blocker && held) blockers.push_back(u.id);
    }
    return blockers;
}

MeleeGame::MeleeGame(MeleeGameConfig cfg)
    : ctx_(std::move(cfg)) {
    const core::Ruleset& rules = core::simulation_ruleset();
    if (!rules.entries().empty())
        std::printf("overmindcore: match rules %s, hash %016llx\n", rules.text().c_str(), static_cast<unsigned long long>(rules.hash()));
    render::actor_during_replay() = false;
    sound_.alerts.set_player(cfg_.human_player >= 0 ? cfg_.human_player : 0);
    ctx_.match.set_action_runner([this](std::int32_t player, const ClientAction& a) { return run_action(player, a); });
    messages_.listen([this](MsgZone zone, const std::string& text) {
        if (zone == MsgZone::Alert) match_log_.add(MatchLogKind::Alert, world_.tick(), std::string(), text);
    });
    ctx_.match.set_localizer([this](std::int32_t player, TimedOrder& t) { return localize_command(player, t); });
}

void MeleeGame::setup(const MeleeSetup& setup, MeleeModels* models,
                      const formats::Model* ground, float map_w, float map_h,
                      const sim::NavGrid* nav, const sim::TerrainMap* placement,
                      float playable_x0, float playable_y0, float playable_x1,
                      float playable_y1) {
    scene_.ground = ground;
    if (setup.no_melee_end) cfg_.no_victory = true;
    camera_.map_w = map_w;
    camera_.map_h = map_h;
    camera_.playable_x0 = playable_x0;
    camera_.playable_y0 = playable_y0;
    camera_.playable_x1 = playable_x1;
    camera_.playable_y1 = playable_y1;
    if (map_w > 0.0f && map_h > 0.0f)
        world_.creep().configure(int(map_w) + 1, int(map_h) + 1, sim::Fixed::from_int(1),
                                 sim::Fixed(), sim::Fixed());
    layout_ = build_melee(world_, setup);
    for (std::size_t p = 0; p < setup.players.size(); ++p)
        world_.set_supply_ceiling(int32_t(p), sim::Fixed::from_int(setup.players[p].food_ceiling));
    for (const sim::Unit& u : world_.units())
        if (u.alive && u.catalog_id == "XelNagaTower")
            world_.register_watchtower(u.id, sim::Fixed::from_double(2.5));
    if (nav) world_.nav() = *nav;
    if (placement) world_.placement() = *placement;
    const std::vector<std::uint32_t> blockers = hand_cells_to_bodies(world_, setup.body_cells);
    open_ground_under_bodies(world_);
    for (const std::uint32_t id : blockers) world_.register_footprint_block(id);
    if (world_.nav().configured())
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive || u.catalog_id.find("Destructible") == std::string::npos) continue;
            world_.register_footprint_block(u.id);
        }
    if (world_.nav().configured())
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive || u.player >= 0 || u.resource_left <= 0) continue;
            world_.register_footprint_block(u.id);
        }
    if (world_.nav().configured())
        for (const sim::Unit& u : world_.units()) {
            static const bool kUnownedOld = std::getenv("OMC_BODY_CELLS_OLD") != nullptr;
            if (!u.alive || (u.player < 0 && (kUnownedOld || u.catalog_id.find("Destructible") != std::string::npos))) continue;
            if (u.speed.raw() != 0 || (u.attributes & sim::kAttrStructure) == 0) continue;
            if (u.resource_left > 0 || u.is_gas) continue;
            world_.register_footprint_block(u.id);
        }
    {
        std::vector<std::uint32_t> towers;
        for (const sim::Unit& u : world_.units()) {
            const std::string& c = u.catalog_id;
            if (u.alive && c.rfind("Collapsible", 0) == 0 && c.find("Tower") != std::string::npos &&
                c.find("Debris") == std::string::npos && c.find("PushUnit") == std::string::npos)
                towers.push_back(u.id);
        }
        const int n = int(towers.size());
        std::vector<int> parent(n);
        for (int i = 0; i < n; ++i) parent[i] = i;
        auto find = [&](int i) {
            while (parent[i] != i) { parent[i] = parent[parent[i]]; i = parent[i]; }
            return i;
        };
        const sim::Fixed r2 = sim::Fixed::from_int(15) * sim::Fixed::from_int(15);
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j) {
                const sim::Unit& a = world_.unit(towers[i]);
                const sim::Unit& b = world_.unit(towers[j]);
                const sim::Fixed dx = a.x - b.x, dy = a.y - b.y;
                if (dx * dx + dy * dy <= r2) parent[find(i)] = find(j);
            }
        for (int root = 0; root < n; ++root) {
            if (find(root) != root) continue;
            std::vector<std::uint32_t> members;
            for (int i = 0; i < n; ++i)
                if (find(i) == root) members.push_back(towers[i]);
            world_.register_conjoined_group(std::move(members));
        }
    }
    world_.set_order_autocast([this](std::uint32_t unit, const std::string& abil, bool on) {
        if (cast_policy_) cast_policy_->set_autocast(unit, abil, on);
    });
    world_.set_order_morph([this](std::uint32_t unit, const std::string& abil) {
        if (OMC_ENV_ONCE("OMC_EFFECT_MORPH_OLD")) return human_morph(unit, abil);
        if (unit >= world_.units().size() || world_.units()[unit].player < 0) return false;
        const std::int32_t was = order_rules_.morph_as_player;
        order_rules_.morph_as_player = world_.units()[unit].player;
        const bool ok = human_morph(unit, abil);
        order_rules_.morph_as_player = was;
        if (!ok) std::fprintf(stderr, "effect morph %s refused for unit %u\n", abil.c_str(), unit);
        return ok;
    });
    world_.set_separation(true);
    world_.set_acceleration(true);
    world_.set_turn_limit(true);
    world_.enable_building_burndown();
    world_.enable_flee_response();
    world_.enable_multi_hit_armor();
    world_.set_projectile_travel(true);
    world_.set_attack_windup(true);
    world_.set_backswing(true);
    world_.set_fire_while_moving(true);
    world_.enable_point_defense();
    world_.set_fog_acquire(true);
    world_.enable_target_priority(true);

    models_ = models;
    clear_model_caches();
    scene_.driver.default_model = models ? models->model_for("Marine") : nullptr;
    for (uint32_t id = 0; id < layout_.unit_type.size(); ++id) {
        const formats::Model* m = nullptr;
        if (models) {
            const std::string& cid =
                id < world_.units().size() ? world_.unit(id).catalog_id : std::string();
            if (!cid.empty()) m = models->model_for(cid);
            if (!m) m = models->model_for(layout_.unit_type[id]);
        }
        scene_.driver.set_model(id, m);
        if (id < layout_.unit_facing_set.size() && layout_.unit_facing_set[id])
            scene_.driver.set_spawn_facing(id, layout_.unit_facing[id]);
    }
    scene_.producer_model = models ? models->model_for("Barracks") : nullptr;
    scene_.bound_count = layout_.unit_type.size();
    scene_.spawn_worker_model.assign(layout_.players.size(), models ? models->model_for("SCV") : nullptr);
    scene_.spawn_army_model.assign(layout_.players.size(), scene_.driver.default_model);
    scene_.spawn_producer_model.assign(layout_.players.size(), scene_.producer_model);

    ctx_.match.create_ais(layout_, camera_.map_w, camera_.map_h, cfg_.ai_difficulty, cfg_.slot_difficulty);

    camera_.control.yaw = -1.5707963f;
    camera_.control.mirror_x = false;
    render::apply_melee_rest_frame(camera_.control);

    if (cfg_.human_player >= 0 && size_t(cfg_.human_player) < setup.players.size()) {
        const MeleePlayerSetup& hp = setup.players[size_t(cfg_.human_player)];
        order_rules_.build.producer_cost = hp.producer_mineral_cost;
        order_rules_.build.producer_gas = hp.producer_gas_cost;
        order_rules_.build.army_cost = hp.army_mineral_cost;
        order_rules_.build.worker_proto = hp.worker;
        order_rules_.build.worker_cost = hp.worker_mineral_cost;
        order_rules_.build.worker_build_time = hp.worker_build_time;
        order_rules_.build.supply_proto = hp.supply_unit;
        order_rules_.build.supply_cost = hp.supply_mineral_cost;
        order_rules_.build.supply_build_time = hp.supply_build_time;
        order_rules_.build.producer_proto = hp.producer;
        order_rules_.build.producer_proto.speed = sim::Fixed();
        order_rules_.build.producer_build_time = hp.producer_build_time;
    }

    if (cfg_.human_player >= 0 && size_t(cfg_.human_player) < setup.players.size()) {
        const MeleePos& st = setup.players[size_t(cfg_.human_player)].start;
        {
            const float fx = float(st.x.to_double()), fy = float(st.y.to_double());
            camera_.control.focus = {fx, fy, ground_z_at(fx, fy)};
        }
        framed_ = true;
    } else {
        render::Vec3 c{0, 0, 0};
        int n = 0;
        for (const Unit& u : world_.units()) {
            c.x += float(u.x.to_double());
            c.y += float(u.y.to_double());
            ++n;
        }
        if (n) {
            const float fx = c.x / float(n), fy = c.y / float(n);
            camera_.control.focus = {fx, fy, ground_z_at(fx, fy)};
            camera_.control.distance = 40.0f;
        }
    }

    replay_.start_log(ctx_);
    replay_.recorder->set_cast_namer([this](std::uint32_t ability) {
        return ability_name(ability);
    });
    ctx_.match.set_recorder(replay_.recorder.get());
    ctx_.match.set_replay_feed([this](ReplayPhase phase) { feed_replay(phase); });
    order_rules_.train_tap.out = &order_rules_.train_events;
    world_.set_train_sink(&order_rules_.train_tap);
    world_.set_order_sink(replay_.recorder.get());
    watch_statistics();

    if (cfg_.human_player >= 0) start_music(race_music_id(human_race()));
}

void MeleeGame::watch_statistics() {
    static const bool kOld = std::getenv("OMC_MATCH_STATS_OLD") != nullptr;
    if (!kOld) world_.set_stat_sink(&replay_.statistics);
    ctx_.match.set_tick_watcher([this] {
        if (!score_by_frame()) observe_score();
        if (kOld) return;
        replay_.statistics.observe(world_);
        if (replay_drive_) replay_.statistics.observe_orders(world_, replay_.source.orders, replay_.cursor);
        else replay_.statistics.observe_orders(world_, replay_.log.orders, replay_.log.orders.size());
    });
}

void MeleeGame::enable_research(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                std::vector<MeleeResearchDriver::ProtoNames> proto_names) {
    ctx_.research = std::make_unique<MeleeResearchDriver>(cat, up);
    ctx_.research->set_world(&world_);
    ctx_.player_catalogs.set_upgrades(ctx_.research->upgrades());
    if (cast_policy_) cast_policy_->set_upgrades(ctx_.research->upgrades());
    cat_ = &cat;
    world_.set_unit_refold([this](sim::Unit& u) {
        if (!order_rules_.upgrade_on_create || !ctx_.upgrade_fold_new || !ctx_.research || !cat_ ||
            !ctx_.research->upgrades()) return;
        const std::string first = u.wpn_id, second = u.wpn2_id;
        fold_unit_lagging(world_, *cat_, *ctx_.research->upgrades(), u);
        if (u.wpn_id != first || u.wpn2_id != second) world_.assign_weapon_side_fx(u);
    });
    sim::RuleAccess::set_upgrade_change(world_, [this](const std::vector<std::string>& had, const std::vector<std::string>& left, sim::Unit& u) {
        if (cat_ && ctx_.research && ctx_.research->upgrades()) change_upgrades_of(*cat_, *ctx_.research->upgrades(), had, left, u);
    });
    world_.set_worker_research(worker_research_of(cat, up, world_));
    if (!std::getenv("OMC_EFFECT_UPGRADE_OLD")) {
        auto names = std::make_shared<std::unordered_map<std::uint32_t, std::string>>(upgrade_field_entries(up));
        std::unordered_set<std::uint32_t> tags;
        for (const auto& kv : *names) tags.insert(kv.first);
        world_.set_effect_field_fold(
            [this, names](std::int32_t player, std::uint32_t tag, std::uint8_t field, std::uint8_t index,
                          sim::Fixed base) {
                if (!ctx_.research || !ctx_.research->upgrades()) return base;
                const std::vector<std::string>& done = world_.researched(player);
                if (done.empty()) return base;
                const auto it = names->find(tag);
                std::string entry = it == names->end() ? std::string() : it->second;
                for (std::size_t k = 0; entry.empty() && k < done.size(); ++k) {
                    if (!data::is_script_write(done[k])) continue;
                    const std::string& written = ctx_.research->upgrades()->resolve(done[k]).front().entry;
                    if (behavior_id_hash(written) == tag) entry = written;
                }
                return entry.empty() ? base : fold_effect_upgrade(*ctx_.research->upgrades(), done, entry, field, index, base);
            },
            std::move(tags));
    }
    if (auto v = cat.tag_default_scalar("CGame", "MixedFormationDiameter"); v && !v->empty())
        armed_.formation_diameter[0] = float(std::strtod(v->c_str(), nullptr));
    if (auto v = cat.tag_default_scalar("CGame", "AirFormationDiameter"); v && !v->empty())
        armed_.formation_diameter[1] = float(std::strtod(v->c_str(), nullptr));
    for (std::size_t p = 0; p < ctx_.match.ais().size(); ++p) {
        MeleeResearchDriver::ProtoNames names =
            p < proto_names.size() ? proto_names[p] : MeleeResearchDriver::ProtoNames{};
        ctx_.research->bind(*ctx_.match.ais()[p], std::move(names));
    }
}

void MeleeGame::bind_actor_rules(const data::Catalog& cat) {
    auto convert = [](const std::vector<data::Catalog::ActorRule>& rows) {
        std::vector<render::ActorEventRule> out;
        out.reserve(rows.size());
        for (const data::Catalog::ActorRule& r : rows) {
            render::ActorEventRule er;
            er.head = r.head;
            er.subject = r.subject;
            er.sub = r.sub;
            er.filters = r.filters;
            er.verb = r.verb;
            er.args = r.args;
            er.target = r.target;
            out.push_back(std::move(er));
        }
        return out;
    };
    scene_.driver.unit_rules = [&cat, convert](const std::string& id) {
        static data::DataCache<std::vector<render::ActorEventRule>> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it == cache.end()) {
            std::vector<render::ActorEventRule> rules = convert(cat.actor_rules(id));
            if (rules.empty() && !std::getenv("OMC_NO_BIRTH_ACTOR_RULES"))
                if (const std::string aid = data::unit_actor_id(cat, id); !aid.empty() && aid != id) rules = convert(cat.actor_rules(aid));
            if (!std::getenv("OMC_NO_PROGRESS_ACTORS")) {
                std::vector<render::ActorEventRule> extra;
                for (render::ActorEventRule& r : rules) {
                    if (r.verb != "Create" || r.args.size() != 1 || !cat.find("CActorProgress", r.args[0])) continue;
                    const std::string pid = r.args[0];
                    std::vector<std::string> stages;
                    for (const core::XmlNode& n : cat.resolved("CActorProgress", pid))
                        if (n.name == "StageArray")
                            if (const std::string* ap = n.attr("AnimProps"); ap && !ap->empty()) stages.push_back(*ap);
                    if (stages.size() != 3) continue;
                    r.verb = "AnimBracketStart";
                    r.args = {pid, stages[0], stages[1], stages[2]};
                    for (const render::ActorEventRule& pr : convert(cat.actor_rules(pid, "CActorProgress"))) {
                        if (pr.verb != "Destroy" || pr.sub == "Start") continue;
                        render::ActorEventRule stop = pr;
                        stop.verb = "AnimBracketStop";
                        stop.args = {pid};
                        extra.push_back(std::move(stop));
                    }
                }
                rules.insert(rules.end(), extra.begin(), extra.end());
            }
            it = cache.emplace(id, std::move(rules)).first;
        }
        return it->second;
    };
    scene_.driver.unit_lookats = [this, &cat](const std::string& id) {
        static data::DataCache<std::vector<render::LookAtDef>> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it == cache.end())
            it = cache.emplace(id, render::lookat_defs_for(cat, scene_.driver.unit_rules
                ? scene_.driver.unit_rules(id) : std::vector<render::ActorEventRule>())).first;
        return it->second;
    };
    scene_.driver.turret_lock_target = [this](std::uint32_t id) { return world_.turret_aim_target(id); };
    if (!std::getenv("OMC_MORPH_START_AT_FINISH"))
        scene_.driver.morph_target = [this](std::uint32_t id) { return world_.morph_target_id(id); };
    if (!std::getenv("OMC_NO_VALIDATE_PLAYER"))
        scene_.driver.validate_player = [this, &cat](int player, const std::string& vid) -> int {
            const data::Catalog::Entry* e = cat.find("CValidator", vid);
            if (!e || player < 0 || e->tag != "CValidatorPlayerRequirement") return -1;
            const std::string req = cat.scalar("CValidator", vid, "Value").value_or("");
            if (req.empty()) return -1;
            const bool find = cat.scalar("CValidator", vid, "Find").value_or("0") != "0";
            const bool met = data::eval_requirement(cat, req, "Use", tech_state_of(player));
            return met == find ? 1 : 0;
        };
    scene_.driver.sub_actor_rules = [&cat, convert](const std::string& id) {
        static data::DataCache<std::vector<render::ActorEventRule>> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it == cache.end()) {
            std::vector<render::ActorEventRule> rules = convert(cat.actor_rules(id, "CActorSound"));
            if (rules.empty()) rules = convert(cat.actor_rules(id, "CActorModel"));
            it = cache.emplace(id, std::move(rules)).first;
        }
        return it->second;
    };
    scene_.driver.harvest_ability = [&cat](const std::string& id) {
        static data::DataCache<std::string> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it != cache.end()) return it->second;
        std::string found;
        for (const std::string& ab : cat.array_links("CUnit", id, "AbilArray")) {
            if (ab.empty() || !cat.is_harvest_ability(ab)) continue;
            found = ab;
            break;
        }
        return cache.emplace(id, found).first->second;
    };
    scene_.driver.burrow_pair = [&cat](const std::string& id) {
        static data::DataCache<render::ActorDriver::BurrowPair> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it != cache.end()) return it->second;
        render::ActorDriver::BurrowPair bp;
        bp.down_ability = cat.burrow_ability(id);
        if (!bp.down_ability.empty()) {
            bp.variant = cat.burrowed_variant(id);
            if (auto k = cat.scalar("CAbil", bp.down_ability, "ActorKey")) bp.down_key = *k;
            if (auto ms = cat.morph_spec(bp.down_ability)) bp.down_ms = ms->morph_time * 1000.0;
            if (!bp.variant.empty()) {
                bp.up_ability = cat.unburrow_ability(bp.variant);
                if (!bp.up_ability.empty()) {
                    if (auto k = cat.scalar("CAbil", bp.up_ability, "ActorKey")) bp.up_key = *k;
                    if (auto ms = cat.morph_spec(bp.up_ability)) bp.up_ms = ms->morph_time * 1000.0;
                }
            }
        }
        return cache.emplace(id, bp).first->second;
    };
    scene_.driver.depot_pair = [&cat](const std::string& id) {
        static data::DataCache<render::ActorDriver::BurrowPair> held;
        auto& cache = held.of(cat);
        auto it = cache.find(id);
        if (it == cache.end()) it = cache.emplace(id, depot_morph_pair(cat, id)).first;
        return it->second;
    };
    scene_.driver.catalog = &cat;
    scene_.floor_height = [this](const sim::Unit& unit, float x, float y) {
        return mission_view_.story_view && cat_ ? room_floor_.height(*cat_, unit, world_.units(), scene_.pick_pose, x, y, ground_z_at(x, y)) : 0.0f;
    };
    scene_.driver.unit_height = [this](const sim::Unit& u) {
        const float x = float(u.x.to_double()), y = float(u.y.to_double());
        float z = u.flying ? air_z_at(x, y) : ground_z_at(x, y);
        if (cat_) {
            float h = scene_.display_height(ctx_, u.catalog_id, false);
            if (u.flying && h <= 0.0f) h = scene_.display_height(ctx_, u.catalog_id, true);
            if (h > 0.0f) z = air_z_at(x, y) + h;
            const float lh = scene_.lift_air_height(u);
            if (lh >= 0.0f) z = ground_z_at(x, y) + lh;
            z += scene_.floor_height(u, x, y);
        }
        return z;
    };
    scene_.driver.cooldown_ability = [this](const sim::Unit& u, int slot) -> std::string {
        if (slot == sim::World::nova_cooldown_slot()) {
            const auto it = scene_.nova_ability_by_unit.find(u.catalog_id);
            if (it != scene_.nova_ability_by_unit.end()) return it->second;
        }
        return std::string();
    };
}

render::ActorDriver::BurrowPair depot_morph_pair(const data::Catalog& cat, const std::string& unit_id) {
    render::ActorDriver::BurrowPair dp;
    dp.down_ability = cat.depot_lower_ability(unit_id);
    if (dp.down_ability.empty()) return dp;
    if (auto ms = cat.morph_spec(dp.down_ability)) {
        dp.variant = ms->target;
        dp.down_ms = ms->morph_time * 1000.0;
    }
    if (dp.variant.empty()) return dp;
    dp.up_ability = cat.morph_button_ability(dp.variant, "Raise");
    if (!dp.up_ability.empty())
        if (auto ms = cat.morph_spec(dp.up_ability)) dp.up_ms = ms->morph_time * 1000.0;
    return dp;
}

void MeleeGame::register_creep_masks(const data::Catalog& cat) {
    for (const std::string& id : cat.ids("CUnit")) {
        auto mask = cat.creep_source_footprint_offsets(id);
        if (mask.empty()) mask = cat.toggled_creep_footprint_offsets(id);
        if (!mask.empty()) world_.register_creep_mask(id, std::move(mask));
    }
}

void MeleeGame::enable_larva(const data::Catalog& cat) {
    std::unordered_map<std::string, int32_t> proto_idx;
    for (const MeleePlayerLayout& pl : layout_.players) {
        const std::uint32_t hall = pl.town_hall;
        if (hall >= world_.units().size() || !world_.unit(hall).alive) continue;
        const std::string hid = world_.unit(hall).catalog_id;
        if (hid.empty()) continue;
        const auto sb = cat.unit_spawn_behavior(hid);
        if (!sb) continue;
        auto it = proto_idx.find(sb->unit);
        int32_t idx;
        if (it == proto_idx.end()) {
            idx = world_.add_spawn_proto(make_unit(cat, sb->unit, 0));
            if (!sb->offsets.empty()) world_.set_spawn_offsets(idx, spawn_slots_of(*sb));
            proto_idx.emplace(sb->unit, idx);
        } else {
            idx = it->second;
        }
        world_.begin_spawner(hall, idx, sb->max_count, sim::Fixed::from_double(sb->period),
                             sb->hard_cap);
        if (sb->release_period > 0) world_.set_inject_release(sim::Fixed::from_double(sb->release_period));
    }
    if (!proto_idx.empty())
        for (const std::string& hid : cat.ids("CUnit"))
            if (const auto sb = cat.unit_spawn_behavior(hid))
                if (auto it = proto_idx.find(sb->unit); it != proto_idx.end()) {
                    world_.register_spawner_type(hid, it->second, sb->max_count, sim::Fixed::from_double(sb->period), sb->hard_cap);
                    if (sb->release_period > 0) world_.set_inject_release(sim::Fixed::from_double(sb->release_period));
                }
    if (!proto_idx.empty())
        world_.set_larva_egg_proto(world_.add_spawn_proto(make_unit(cat, "Egg", 0)));
}

void MeleeGame::enable_collapsible_debris(const data::Catalog& cat) {
    if (world_.conjoined_count() == 0) return;
    sim::Unit debris = make_unit(cat, "CollapsibleRockTowerDebris", 0);
    debris.player = -1;
    debris.alive = true;
    world_.set_conjoined_debris_proto(world_.add_spawn_proto(std::move(debris)));
}

void MeleeGame::enable_broodlings(const data::Catalog& cat) {
    std::unordered_map<std::string, int32_t> proto_idx;
    for (const std::string& id : cat.ids("CUnit")) {
        const auto spec = cat.attack_spawn_of(id);
        if (!spec) continue;
        static const bool kEscortOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
        if (!kEscortOld)
            if (const auto mag = cat.interceptor_magazine_of(id); mag && mag->external && !mag->external_angles.empty()) continue;
        auto it = proto_idx.find(spec->unit);
        int32_t idx;
        if (it == proto_idx.end()) {
            sim::Unit brood = make_unit(cat, spec->unit, 0);
            brood.alive = true;
            brood.time_life = sim::Fixed::from_double(spec->life);
            idx = world_.add_spawn_proto(std::move(brood));
            proto_idx.emplace(spec->unit, idx);
        } else {
            idx = it->second;
        }
        world_.register_attack_spawn(id, idx, spec->count);
    }
}

void MeleeGame::enable_interceptors(const data::Catalog& cat) {
    std::unordered_map<std::string, int32_t> proto_idx;
    for (const std::string& id : cat.ids("CUnit")) {
        const auto spec = cat.interceptor_magazine_of(id);
        static const bool kEmptyOld = std::getenv("OMC_HANGAR_EMPTY_OLD") != nullptr || std::getenv("OMC_MAGAZINE_EMPTY_START_OLD") != nullptr;
        if (!spec || spec->count_max <= 0 || (kEmptyOld ? spec->count <= 0 : spec->count < 0 || cat.calldown_magazine(spec->ability))) continue;
        static const bool kEscortOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
        const bool escorts = !kEscortOld && spec->external && !spec->external_angles.empty();
        if (cat.attack_spawn_of(id) && !escorts) continue;
        auto it = proto_idx.find(spec->unit);
        int32_t idx;
        if (it == proto_idx.end()) {
            sim::Unit ic = make_unit(cat, spec->unit, 0);
            ic.alive = true;
            idx = world_.add_spawn_proto(std::move(ic));
            proto_idx.emplace(spec->unit, idx);
        } else {
            idx = it->second;
        }
        world_.register_interceptor_arm(id, idx, spec->count, spec->count_max,
                                        sim::Fixed::from_double(spec->leash),
                                        sim::Fixed::from_double(spec->build_time),
                                        sim::Fixed::from_double(spec->launch_range), sim::Fixed::from_double(spec->launch_scan));
        sim::ScriptAccess::set_hangar_limits(world_, id, spec->limit_upgrades);
        static const bool kLaunchOld = std::getenv("OMC_CARRIER_LAUNCH_OLD") != nullptr;
        if (!kLaunchOld && !spec->launch_periods.empty()) {
            std::vector<sim::Fixed> base, up;
            for (const double p : spec->launch_periods) base.push_back(sim::Fixed::from_double(p));
            for (const double p : spec->launch_periods_up) up.push_back(sim::Fixed::from_double(p));
            world_.register_interceptor_launch(id, std::move(base), spec->launch_count, spec->launch_upgrade, std::move(up));
        }
        if (escorts) {
            std::vector<sim::Fixed> angles;
            for (const double a : spec->external_angles) angles.push_back(sim::Fixed::from_double(a * 3.14159265358979 / 180.0));
            world_.register_interceptor_external(id, std::move(angles));
        }
        static const bool kHangarOld = std::getenv("OMC_HANGAR_QUEUE_OLD") != nullptr;
        if (!kHangarOld && spec->queue_size > 0)
            world_.register_interceptor_hangar(id, spec->queue_size, spec->minerals, spec->gas, spec->auto_build,
                                               spec->auto_build_on, spec->show_status);
    }
}

void MeleeGame::enable_novas(const data::Catalog& cat) {
    for (const std::string& id : cat.ids("CUnit")) {
        const auto spec = cat.nova_launch_of(id);
        if (!spec || spec->speed <= 0 || spec->damage <= 0 || spec->radius <= 0 || spec->duration <= 0)
            continue;
        const sim::Fixed cd = ability_cooldown_sec(cat, spec->ability);
        world_.register_nova_launch(id, sim::Fixed::from_double(spec->speed),
                                    sim::Fixed::from_double(spec->radius),
                                    sim::Fixed::from_double(spec->damage),
                                    sim::Fixed::from_double(spec->shield_bonus),
                                    sim::Fixed::from_double(spec->duration), cd);
        scene_.nova_ability_by_unit[id] = spec->ability;
        scene_.nova_body_by_unit[id] = spec->unit;
        std::vector<std::pair<std::string, int>> todo{{spec->expire, 0}};
        std::vector<std::string> seen;
        while (!todo.empty() && scene_.nova_blast_by_unit.count(id) == 0) {
            const auto [eff, depth] = todo.front();
            todo.erase(todo.begin());
            if (eff.empty() || depth > 4 || std::find(seen.begin(), seen.end(), eff) != seen.end()) continue;
            seen.push_back(eff);
            for (const data::Catalog::ActorSubscription& s : cat.actors_on("Effect", eff, "Start")) {
                if (s.family != "CActorModel") continue;
                const std::string mid = cat.scalar("CActorModel", s.actor, "Model").value_or(s.actor);
                if (cat.scalar("CModel", mid, "Model").value_or("").empty()) continue;
                scene_.nova_blast_by_unit[id] = mid;
                break;
            }
            for (const std::string& sub : cat.array_links("CEffect", eff, "EffectArray")) todo.emplace_back(sub, depth + 1);
        }
    }
}

void MeleeGame::enable_ai_casting(const data::Catalog& cat,
                                  const std::vector<std::pair<std::string, std::string>>& regs) {
    cast_policy_ = std::make_unique<CastPolicy>(cat);
    cat_ = &cat;
    wire_cast_folds();
    for (const auto& [unit_id, abil_id] : regs)
        cast_policy_->register_offensive(world_, unit_id, abil_id);
}

int MeleeGame::enable_ai_casting_from_roster(const data::Catalog& cat) {
    cast_policy_ = std::make_unique<CastPolicy>(cat);
    cat_ = &cat;
    wire_cast_folds();
    int registered = 0;
    for (std::size_t i = 0; i < kNumCasterCompositions; ++i) {
        const CasterComposition& c = kCasterCompositions[i];
        const int before = registered;
        std::set<std::string> seen;
        for (const auto& [abil_id, cmd_index] : cat.unit_ability_commands(c.caster)) {
            (void)cmd_index;
            if (abil_id.empty() || !seen.insert(abil_id).second) continue;
            const auto* ce = cat.find("CAbil", abil_id);
            if (!ce || ce->tag != "CAbilEffectTarget") continue;
            if (cast_policy_->register_offensive(world_, c.caster, abil_id)) ++registered;
        }
        if (registered == before && cast_policy_->register_offensive(world_, c.caster, c.ability))
            ++registered;
    }
    struct SelfBuff {
        const char* unit;
        const char* abil;
    };
    static const SelfBuff kSelfBuffs[] = {{"Marine", "Stimpack"}, {"Marauder", "StimpackMarauder"}};
    for (const SelfBuff& sb : kSelfBuffs)
        if (cast_policy_->register_selfcast(world_, sb.unit, sb.abil, sim::Fixed::from_int(7)))
            ++registered;
    auto authored_trigger_range = [&cat](const char* abil) {
        if (const auto ac = cat.scalar("CAbil", abil, "AutoCastRange"); ac && !ac->empty())
            return sim::Fixed::parse(*ac);
        const auto r = cat.scalar("CAbil", abil, "Range");
        return (r && !r->empty()) ? sim::Fixed::parse(*r) : sim::Fixed();
    };
    if (cast_policy_->register_support(world_, "Medivac", "MedivacHeal",
                                       authored_trigger_range("MedivacHeal")))
        ++registered;
    if (cast_policy_->register_support(world_, "Queen", "Transfusion",
                                       authored_trigger_range("Transfusion")))
        ++registered;
    if (cast_policy_->register_support(world_, "ShieldBattery", "ShieldBatteryRechargeEx5",
                                       authored_trigger_range("ShieldBatteryRechargeEx5")))
        ++registered;
    return registered;
}

std::array<float, 4> MeleeGame::unit_team_colour(std::uint32_t id, bool selected) const {
    publish_alliance_tint();
    if (id >= world_.units().size()) return {0, 0, 0, -1.0f};
    return team_colour_for(cat_, world_.units()[id].player, selected);
}

void MeleeGame::publish_alliance_tint() const {
    AllianceTint& t = g_alliance_tint;
    t.on = hud_ui_.minimap.alliance_colors && !mission_view_.hooks.menu_items.own_colours && cat_ && cfg_.human_player >= 0;
    if (!t.on) return;
    const bool blind = player_options().color_blind;
    if (t.cat != cat_ || t.blind != blind) {
        t.cat = cat_;
        t.blind = blind;
        const char* kIndex[4] = {"Self", "Ally", "Hostile", "Neutral"};
        for (int k = 0; k < 4; ++k) t.colour[k] = blind ? blind_colour(SideColour(k)) : cat_->override_color(kIndex[k]);
    }
    const int n = int(layout_.players.size());
    t.rel.assign(std::size_t(n > 0 ? n : 0), 2);
    for (int p = 0; p < n; ++p)
        t.rel[std::size_t(p)] = p == cfg_.human_player ? 0 : world_.are_allied(p, cfg_.human_player) ? 1 : 2;
}

void MeleeGame::surrender(int player) {
    if (player < 0 || surrendered_player_ >= 0 || outcome_ != MatchResult::Outcome::Ongoing) return;
    note_mission_input({MissionInputKind::Surrender, 0, player});
    const int viewer = cfg_.human_player >= 0 ? cfg_.human_player : 0;
    static const bool kLocalOld = std::getenv("OMC_SURRENDER_LOCAL_OLD") != nullptr ||
                                  std::getenv("OMC_SURRENDER_DECIDES_MATCH") != nullptr;
    if (!kLocalOld && !replay_drive_ && !cfg_.mission) {
        if (!ctx_.match.leave(player)) return;
        if (player == viewer) {
            surrendered_player_ = player;
            outcome_ = MatchResult::Outcome::Defeat;
        }
        return;
    }
    if (layout_.players.size() > 2 && player != viewer && !std::getenv("OMC_SURRENDER_DECIDES_MATCH")) {
        if (player >= int(layout_.players.size())) return;
        world_.player(player).defeated = true;
        return;
    }
    if (layout_.players.size() > 2 && player < int(layout_.players.size())) world_.player(player).defeated = true;
    surrendered_player_ = player;
    outcome_ = player == viewer ? MatchResult::Outcome::Defeat : MatchResult::Outcome::Victory;
}

bool MeleeGame::viewer_defeated() const {
    if (outcome_ != MatchResult::Outcome::Ongoing) return false;
    return MatchResult::viewer_defeated(world_, cfg_.human_player >= 0 ? cfg_.human_player : 0);
}

void MeleeGame::wire_addon_bodies() {
    if (!cat_) return;
    world_.set_addon_body_factory(addon_body_factory(*cat_));
    if (std::getenv("OMC_PLACED_ADDON_OLD")) return;
    world_.adopt_placed_addons([this](const std::string& id) { return OrderRules::addon_kind_of(*cat_, id); });
}

void MeleeGame::enable_ai_tech_gate(const data::Catalog& cat) {
    cat_ = &cat;
    world_.set_requirement_gate([this](std::int32_t player, const std::string& req_id) {
        if (!cat_ || player < 0) return true;
        return data::eval_requirement(*cat_, req_id, "Use", tech_state_of(player));
    });
    world_.set_train_gate([this](std::uint32_t producer, const std::string& unit_id, bool at_site) {
        if (!cat_ || producer >= world_.units().size()) return true;
        const sim::Unit& p = world_.units()[producer];
        if (p.catalog_id.empty()) return true;
        if (!order_rules_.train_gate_strict) {
            if (p.player == cfg_.human_player) return true;
            for (const data::Catalog::TrainProduct& tp : cat_->unit_train_products(p.catalog_id))
                if (tp.unit == unit_id)
                    return order_rules_.production.can_produce(*cat_, tp.ability, unit_id, tech_state_of(p.player, producer));
            return true;
        }
        const std::string ability = train_ability_listed(producer, unit_id, at_site);
        if (ability.empty()) return false;
        return order_rules_.production.can_produce(*cat_, ability, unit_id, tech_state_of(p.player, producer));
    });
}

void MeleeGame::build_actor_catalog(const data::Catalog& cat) {
    scene_.actors.reset(new data::ActorCatalog());
    scene_.actors->build(cat);
    scene_.rules.clear();
}

std::uint32_t MeleeGame::spawn(sim::Unit proto, const std::string& token,
                               const formats::Model* model, sim::Fixed x, sim::Fixed y) {
    proto.x = x;
    proto.y = y;
    std::uint32_t id = world_.add_unit(proto);
    if (layout_.unit_type.size() <= id) layout_.unit_type.resize(id + 1);
    layout_.unit_type[id] = token;
    scene_.driver.set_model(id, model);
    if (scene_.bound_count <= id) scene_.bound_count = id + 1;
    return id;
}

void MeleeGame::set_worker_transfer(bool on) {
    for (auto& a : ctx_.match.ais())
        if (a) a->set_worker_transfer(on);
}

bool MeleeGame::debug_create(const std::string& unit_id_in, float x, float y, float facing) {
    const bool enemy = !unit_id_in.empty() && unit_id_in[0] == '!';
    const std::string unit_in = enemy ? unit_id_in.substr(1) : unit_id_in;
    const bool founding = !unit_in.empty() && unit_in[0] == '~';
    const std::string unit_id = founding ? unit_in.substr(1) : unit_in;
    if (!cat_ || cfg_.human_player < 0 || !cat_->find("CUnit", unit_id)) return false;
    int first_hostile = cfg_.human_player == 0 ? 1 : 0;
    for (int p = 0; p < int(layout_.players.size()); ++p)
        if (!world_.are_allied(p, cfg_.human_player)) {
            first_hostile = p;
            break;
        }
    const int owner = enemy ? first_hostile : cfg_.human_player;
    sim::Unit proto = make_unit(*cat_, unit_id, owner);
    if (facing > -100.0f) {
        proto.facing = sim::Fixed::from_double(double(facing));
        proto.facing_random = false;
    }
    proto.x = sim::Fixed::from_double(double(x));
    proto.y = sim::Fixed::from_double(double(y));
    if (founding) proto.speed = sim::Fixed();
    if (proto.needs_power && !std::getenv("OMC_DEBUG_CREATE_UNMANAGED_POWER")) proto.power_managed = true;
    const std::uint32_t id = world_.add_unit(proto);
    if (layout_.unit_type.size() <= id) layout_.unit_type.resize(id + 1);
    layout_.unit_type[id] = unit_id;
    if (facing > -100.0f &&
        !std::getenv("OMC_DEBUG_CREATE_NO_SPAWN_FACING")) scene_.driver.set_spawn_facing(id, facing);
    if (!founding) scene_.driver.set_placed(id);
    if (founding) {
        double secs = 0.0;
        for (const char* worker : {"Drone", "Probe", "SCV"})
            for (const auto& bp : cat_->unit_build_products(worker))
                if (bp.unit == unit_id && bp.time > 0) secs = bp.time;
        if (secs <= 0.0) return false;
        sim::Fixed start_hp = sim::Fixed::from_raw(world_.units()[id].hp_max.raw() / 10);
        if (start_hp.raw() <= 0) start_hp = sim::Fixed::from_int(1);
        world_.start_construction(id, sim::Fixed::from_double(secs), start_hp);
    }
    return true;
}

bool MeleeGame::debug_morph(const std::string& from_unit, const std::string& morph_abil_at) {
    if (!cat_ || cfg_.human_player < 0) return false;
    std::string morph_abil = morph_abil_at;
    float tx = 0.0f, ty = 0.0f;
    bool at = false;
    if (const std::size_t p = morph_abil_at.find('@'); p != std::string::npos) {
        morph_abil = morph_abil_at.substr(0, p);
        at = std::sscanf(morph_abil_at.c_str() + p + 1, "%f,%f", &tx, &ty) == 2;
    }
    world_.player(cfg_.human_player).minerals += 5000;
    world_.player(cfg_.human_player).gas += 5000;
    if (const auto ms = cat_->morph_spec(morph_abil)) {
        std::string chain;
        for (const std::string& c : ms->chain) chain += c + " ";
        std::fprintf(stderr, "[morph] spec %s: time %.2f target %s chain %s\n", morph_abil.c_str(), ms->morph_time, ms->target.c_str(), chain.c_str());
    }
    const std::string bdown = cat_->burrow_ability(from_unit);
    const std::string bvar = bdown.empty() ? std::string() : cat_->burrowed_variant(from_unit);
    const std::string bup = bvar.empty() ? std::string() : cat_->unburrow_ability(bvar);
    const bool burrow_down = (morph_abil.rfind("Burrow", 0) == 0 && morph_abil.size() > 4 && morph_abil.compare(morph_abil.size() - 4, 4, "Down") == 0) ||
                             (!bdown.empty() && morph_abil == bdown);
    const bool burrow_up = (morph_abil.rfind("Burrow", 0) == 0 && morph_abil.size() > 2 && morph_abil.compare(morph_abil.size() - 2, 2, "Up") == 0) ||
                           (!bup.empty() && morph_abil == bup);
    if (const auto mg = cat_->merge_spec(morph_abil)) {
        std::vector<std::uint32_t> two;
        for (const Unit& u : world_.units())
            if (u.alive && u.player == cfg_.human_player && u.catalog_id == from_unit && !world_.is_morphing(u.id)) two.push_back(u.id);
        if (two.size() < 2 || mg->target.empty()) return false;
        static const bool kRawOld = std::getenv("OMC_MERGE_RAW_OLD") != nullptr;
        std::size_t pa = 0, pb = 1;
        if (!kRawOld) {
            std::int64_t best_d2 = -1;
            for (std::size_t i = 0; i < two.size(); ++i)
                for (std::size_t j = i + 1; j < two.size(); ++j) {
                    const sim::Unit& ua = world_.unit(two[i]);
                    const sim::Unit& ub = world_.unit(two[j]);
                    const std::int64_t dx = std::int64_t(ua.x.raw()) - ub.x.raw();
                    const std::int64_t dy = std::int64_t(ua.y.raw()) - ub.y.raw();
                    const std::int64_t d2 = dx * dx + dy * dy;
                    if (best_d2 < 0 || d2 < best_d2) {
                        best_d2 = d2;
                        pa = i;
                        pb = j;
                    }
                }
        }
        const std::int32_t proto = world_.add_spawn_proto(make_unit(*cat_, mg->target, cfg_.human_player));
        return world_.merge_units(two[pa], two[pb], proto, sim::Fixed::from_double(mg->time));
    }
    for (const Unit& u : world_.units())
        if (u.alive && u.player == cfg_.human_player && u.catalog_id == from_unit && !world_.is_morphing(u.id) &&
            !world_.is_burrowing(u.id)) {
            if (burrow_down || burrow_up) {
                if (u.burrowed == burrow_down) continue;
                return human_burrow(u.id, burrow_down);
            }
            if (const std::string dl = cat_->depot_lower_ability(from_unit); !dl.empty()) {
                const auto dms = cat_->morph_spec(dl);
                const bool to_down = morph_abil == dl;
                if (to_down || (dms && morph_abil == cat_->morph_button_ability(dms->target, "Raise"))) {
                    static const bool kTargetOld = std::getenv("OMC_DEPOT_CARD_TARGET_OLD") != nullptr;
                    if (kTargetOld ? (u.lowered == to_down || world_.is_depot_morphing(u.id)) : world_.depot_shown_lowered(u) == to_down)
                        continue;
                    return human_depot(u.id, to_down);
                }
            }
            if (at && morph_abil == "LiberatorMorphtoAG")
                return human_siege_defender(u.id, sim::Fixed::from_double(tx), sim::Fixed::from_double(ty));
            return human_morph(u.id, morph_abil);
        }
    return false;
}

void MeleeGame::set_spawn_models(int player, const formats::Model* worker,
                                 const formats::Model* army, const formats::Model* producer) {
    if (player < 0) return;
    const size_t p = size_t(player);
    if (scene_.spawn_worker_model.size() <= p) scene_.spawn_worker_model.resize(p + 1, nullptr);
    if (scene_.spawn_army_model.size() <= p) scene_.spawn_army_model.resize(p + 1, nullptr);
    if (scene_.spawn_producer_model.size() <= p) scene_.spawn_producer_model.resize(p + 1, nullptr);
    if (worker) scene_.spawn_worker_model[p] = worker;
    if (army) scene_.spawn_army_model[p] = army;
    if (producer) scene_.spawn_producer_model[p] = producer;
}

void MeleeGame::bind_catalog(const data::Catalog& cat) {
    cat_ = &cat;
    {
        static const bool kOld = std::getenv("OMC_WATCHTOWER_RULES_OLD") != nullptr;
        const double range = cat.watchtower_capture_range();
        if (!kOld && range > 0.0)
            world_.configure_watchtowers(sim::Fixed::from_double(range),
                                         cat.watchtower_same_cliff(), true);
    }
    scene_.cloak_look_bound = 0;
    wire_addon_bodies();
    build_actor_catalog(cat);
    camera_.follow.p = camera_follow_params(cat, melee_camera_profile(cat));
    order_rules_.production.build(cat);
    app::enable_train_rows(world_, cat, [this] { return ctx_.research ? ctx_.research->upgrades() : nullptr; });
    app::enable_death_unload(world_, cat);
    app::enable_behavior_switches(world_, cat);
    app::enable_cargo_behaviors(world_, cat);
    wire_restocks();
    AlertWatcher::Overlap ov;
    auto num = [&](const char* f, float& out) {
        if (auto v = cat.scalar_num("CAlert", "Attack", f)) out = float(*v);
    };
    num("OverlapDuration", ov.duration);
    num("OverlapLocalRadius", ov.local_radius);
    num("Life", ov.life);
    if (auto v = cat.scalar_num("CAlert", "Attack", "OverlapLocalCount")) ov.local_count = int(*v);
    if (auto v = cat.scalar_num("CAlert", "Attack", "OverlapGlobalCount")) ov.global_count = int(*v);
    sound_.alerts.set_overlap(ov);
}

void MeleeGame::set_ai_stock_gas(bool on) {
    for (auto& a : ctx_.match.ais())
        if (a) a->set_stock_gas(on);
}

void MeleeGame::set_hunt_gas(bool on) {
    for (auto& a : ctx_.match.ais())
        if (a) a->set_hunt_gas(on);
}

}

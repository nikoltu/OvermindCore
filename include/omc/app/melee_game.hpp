#pragma once

#include "omc/core/env_once.hpp"
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/data/sound_events.hpp"
#include "omc/formats/placed_objects.hpp"
#include "omc/render/audio_sink.hpp"

#include "omc/ai/difficulty.hpp"
#include "omc/ai/melee_ai.hpp"
#include "omc/app/mission_hooks.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/app/mission_view.hpp"
#include "omc/app/hud.hpp"
#include "omc/rules/ability.hpp"
#include "omc/app/morph_plan.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ability_card.hpp"
#include "omc/app/alerts.hpp"
#include "omc/app/command_bind.hpp"
#include "omc/app/control.hpp"
#include "omc/app/camera_bookmarks.hpp"
#include "omc/app/camera_follow_data.hpp"
#include "omc/render/camera_follow.hpp"
#include "omc/render/fog_field.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/app/hud_catalog_cache.hpp"
#include "omc/app/hud_layout.hpp"
#include "omc/app/hud_message_log.hpp"
#include "omc/app/hud_buttons.hpp"
#include "omc/app/hud_ui_state.hpp"
#include "omc/app/hud_view.hpp"
#include "omc/session/game_clock.hpp"
#include "omc/app/control_groups.hpp"
#include "omc/app/match_leave.hpp"
#include "omc/app/match_result.hpp"
#include "omc/app/live_portraits.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/melee_models.hpp"
#include "omc/session/replay.hpp"
#include "omc/app/replay_fog.hpp"
#include "omc/app/replay_states.hpp"
#include "omc/app/cast_policy.hpp"
#include "omc/app/melee_research.hpp"
#include "omc/app/match.hpp"
#include "omc/app/match_context.hpp"
#include "omc/app/match_scene.hpp"
#include "omc/app/match_sound.hpp"
#include "omc/app/melee_audio.hpp"
#include "omc/app/armed_command.hpp"
#include "omc/app/camera_rig.hpp"
#include "omc/app/fog_view.hpp"
#include "omc/app/order_rules.hpp"
#include "omc/app/pointer_input.hpp"
#include "omc/app/replay_session.hpp"
#include "omc/app/script_actors.hpp"
#include "omc/app/script_orders.hpp"
#include "omc/app/match_stats.hpp"
#include "omc/app/room_floor.hpp"
#include "omc/app/selection.hpp"
#include "omc/app/tooltip.hpp"
#include "omc/app/touch_controls.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/ui/layout.hpp"
#include "omc/data/production.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/render/actor.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/app/effect_actor_host.hpp"
#include "omc/audio/pcm_cache.hpp"
#include "omc/render/camera_control.hpp"
#include "omc/render/cloak_look.hpp"
#include "omc/render/decals.hpp"
#include "omc/render/fog.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/render/input.hpp"
#include "omc/render/scene.hpp"
#include "omc/render/unit_overlay.hpp"
#include "omc/sim/mule.hpp"
#include "omc/core/nav_grid.hpp"
#include "omc/sim/ruleset.hpp"
#include "omc/sim/scan_sweep.hpp"
#include "omc/sim/score.hpp"
#include "omc/sim/vision.hpp"
#include "omc/sim/world.hpp"

namespace omc::formats {
struct Model;
struct PlacedDoodad;
}

namespace omc::data {
class Catalog;
class ActorCatalog;
class AudioCatalog;
}
namespace omc::casc {
class Storage;
}
namespace omc::campaign {
class ScriptSounds;
}

namespace omc::app {

class NetPlay;
enum class NetExit : std::uint8_t;

sim::World::AddonBodyFactory addon_body_factory(const data::Catalog& cat);

int card_slot_for_key(const CommandCard& card, char key);
int card_slot_for_keys(const CommandCard& card, const std::vector<std::string>& keys);
bool hotkey_names_match(const std::string& spec, const std::vector<std::string>& keys);

struct ConsolePanel;
struct OrderCueState;

render::ActorDriver::BurrowPair depot_morph_pair(const data::Catalog& cat, const std::string& unit_id);

std::array<float, 4> team_colour_for(const data::Catalog* cat, int player, bool selected);
const std::array<IconAtlas::Icon, 9>& hud_border_pieces(const std::string& key, const IconAtlas::Icon& src);
std::array<float, 4> team_emissive_for(const data::Catalog* cat, int player);
void set_map_team_slots(const std::array<int, 16>& slots);
std::array<int, 16> map_team_slots();
std::array<std::uint8_t, 3> minimap_attacked_rgb(const data::Catalog* cat, int player);

bool score_by_frame();

class MeleeGame {
    friend struct MatchBytes;
    friend struct MeleeGameProbe;
public:
    explicit MeleeGame(MeleeGameConfig cfg = {});
    MeleeGame(const MeleeGame&) = delete;
    MeleeGame& operator=(const MeleeGame&) = delete;
    ~MeleeGame() {
        if (render::TextureDecodePool* pool = render::TextureDecodePool::existing()) pool->drain();
    }

    void setup(const MeleeSetup& setup, MeleeModels* models,
               const formats::Model* ground, float map_w, float map_h,
               const sim::NavGrid* nav = nullptr,
               const sim::TerrainMap* placement = nullptr, float playable_x0 = -1.0f,
               float playable_y0 = -1.0f, float playable_x1 = -1.0f, float playable_y1 = -1.0f);

    void set_ui_storage(casc::Storage* store) { ui_store_ = store; }

    void set_doodads(const std::vector<formats::PlacedDoodad>* d) { scene_.doodads = d; }
    void set_fluff(const std::vector<formats::PlacedDoodad>* d) { scene_.fluff = d; }
    void set_camera_bounds_x(float left, float right) { camera_.cam_left = left; camera_.cam_right = right; }
    void set_script_camera_limits(std::optional<CameraRig::Limits> l) { camera_.script_limits = l; }
    const CameraRig& camera_rig() const { return camera_; }
    void set_camera_bounds_y(float bottom) { camera_.cam_bottom = bottom; }
    void set_cliffs(const std::vector<render::SceneInstance>* c, std::uint32_t first_piece) { scene_.cliffs = c; scene_.ground_piece_region = first_piece; }

    void set_tier_heights(std::vector<float> th) { camera_.tier_heights = std::move(th); }
    void set_air_floor(float z);
    float air_z_at(float wx, float wy) const { return camera_.air_z_at(ctx_, wx, wy); }
    void set_water(const formats::Model* water, const std::array<float, 4>& rgba);
    void set_script_ground_target(GroundCuts* cuts, std::vector<std::string> water_types, float z_offset);
    void set_script_ground(const campaign::GroundState& state);
    void set_script_ground_tick(double tick) { scene_.script_ground_tick = tick; }
    void set_map_water_xml(const std::vector<std::uint8_t>& xml);
    void set_roads(const formats::Model* roads) { scene_.roads = roads; }
    void set_minimap_image(const std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) { fog_view_.set_terrain_image(rgba, w, h); }
    void set_vertex_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h) { camera_.set_vertex_heights(std::move(grid), w, h); }
    float vertex_ground_at(float wx, float wy) const { return camera_.vertex_ground_at(ctx_, wx, wy); }
    void set_ground_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h) { camera_.set_ground_heights(std::move(grid), w, h); }
    void rebuild_air_layer() { camera_.rebuild_air_layer(); }
    const std::vector<float>& air_layer() const { return camera_.air_layer; }

    using ConsoleRenderer = HudView::ConsoleRenderer;
    void set_console_renderer(ConsoleRenderer fn) { hud_.console_renderer = std::move(fn); }
    void refresh_console_texture() { hud_.refresh_console(); } void make_hud_ahead(int race, std::uint32_t view_w, std::uint32_t view_h);
    std::string console_skin_id() const { return console_skin_id_for_race(human_race()); }
    using PortraitRenderer = HudView::PortraitRenderer;
    void set_portrait_renderer(PortraitRenderer fn) { portrait_renderer_ = std::move(fn); }
    void set_selection_warm(bool on) { selection_warm_ = on; }
    void set_portrait_hz(float hz) { portrait_hz_ = hz > 0.0f ? hz : 0.0f; }
    void set_portrait_async(bool on) { portrait_async_ = on; }
    void set_warm_foreign(bool on) { warm_foreign_ = on; }
    void set_card_cache(bool on) { card_cache_on_ = on; }
    void set_morph_transition_models(bool on) { scene_.morph_transition_models = on; }
    void set_morph_upgrade_fold(bool on) { order_rules_.morph_upgrade_fold = on; }
    void set_morph_lock_order(bool on) { order_rules_.morph_lock_order = on; }
    void set_morph_swap_at_data(bool on) { order_rules_.morph_swap_at_data = on; }
    void set_morph_behaviors_sim(bool on) { order_rules_.morph_behaviors_sim = on; }
    void set_upgrade_fold_new(bool on) { ctx_.upgrade_fold_new = on; }
    void set_upgrade_on_create(bool on) { order_rules_.upgrade_on_create = on; }
    void set_abil_upgrade_fold(bool on) { order_rules_.abil_upgrade_fold = on; }
    void set_defender_range(bool on) { order_rules_.defender_range = on; }
    double player_abil_field(std::int32_t player, const std::string& abil, const std::string& field, double base) const {
        return order_rules_.player_abil_field(ctx_, player, abil, field, base);
    }
    sim::Unit research_body(const std::string& unit_id, std::int32_t player) const {
        return OrderRules::research_body(ctx_, unit_id, player);
    }
    void burrow_last_target(std::uint32_t id, bool down, const std::string& abil) {
        OrderRules::burrow_last_target(ctx_, id, down, abil);
    }
    std::optional<data::Catalog::MorphSpec> player_morph_spec(std::int32_t player, const std::string& abil) const {
        return order_rules_.player_morph_spec(ctx_, player, abil);
    }
    void set_timed_burrow(bool on) { order_rules_.timed_burrow = on; }
    void set_morph_cocoon_models(bool on) { scene_.morph_cocoon_models = on; }
    void set_zone_markers(bool on) { scene_.zone_markers = on; }
    void set_actor_game_clock(bool on) { scene_.actor_game_clock = on; }
    bool human_burrow(std::uint32_t id, bool down);
    void set_timed_depot(bool on) { order_rules_.timed_depot = on; }
    bool human_depot(std::uint32_t id, bool down);
    void set_construction_child_team(bool on) { scene_.construction_child_team = on; }
    float portrait_hz() const { return portrait_hz_; }

    float ground_z_at(float wx, float wy) const { return camera_.ground_z_at(ctx_, wx, wy); }

    struct GroundZ : GroundHeight {
        explicit GroundZ(const MeleeGame* g) : game(g) {}
        const MeleeGame* game = nullptr;
        float z_at(float wx, float wy) const override { return game->ground_z_at(wx, wy); }
        float max_z() const override;
    };

    Control make_control(const render::Mat4& mvp, std::uint32_t view_w, std::uint32_t view_h,
                         std::int32_t player) const {
        Control c(mvp, view_w, view_h, player);
        c.set_ground_height(&ground_height_);
        if (!OMC_ENV_ONCE("OMC_PICK_EXTENT_OLD")) c.set_pick_volumes(&pick_volumes_);
        wire_pick_seen(c);
        wire_box_rules(c);
        return c;
    }
    void wire_pick_seen(Control& c) const;
    void wire_box_rules(Control& c) const;
    void set_select_rules_672(bool on) { pointer_.select_rules_672 = on; }
    int select_rank(const sim::Unit& u) const;

    using PickPose = MatchScene::PickPose;
    const std::vector<PickPose>& pick_poses() const { return scene_.pick_pose; }
    std::uint32_t click_select_at(const Control& ctrl, const ScreenPoint& p) const;
    std::uint32_t mission_unit_at(float x, float y, std::uint32_t view_w, std::uint32_t view_h, bool pressed = false) const;
    struct PickVolumesOf : PickVolumes {
        explicit PickVolumesOf(const MeleeGame* g) : game(g) {}
        const MeleeGame* game = nullptr;
        bool volumes(std::uint32_t id, std::vector<PickVolume>& out) const override;
        bool bounds(std::uint32_t id, std::vector<PickVolume>& out) const override;
        bool may_hit(std::uint32_t id, const float* o, const float* d) const override;
        std::uint32_t drawn_at(const float* o, const float* d, const std::function<bool(std::uint32_t)>& wanted, float* t) const override;
        bool broadphase = true;
        mutable std::map<std::pair<std::uint64_t, int>, float> reach;
    };
    void set_pick_broadphase(bool on) { pick_volumes_.broadphase = on; }
    void set_spawn_models(int player, const formats::Model* worker, const formats::Model* army,
                          const formats::Model* producer);

    void set_build_verb(sim::BuildVerb verb) { order_rules_.build_verb = verb; }
    sim::BuildVerb build_verb_for(std::uint32_t builder) const {
        return order_rules_.build_verb_for(ctx_, builder);
    }

    void enable_research(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         std::vector<MeleeResearchDriver::ProtoNames> proto_names);
    void bind_catalog(const data::Catalog& cat);
    void begin_research(int player, const std::string& id, sim::Fixed delay, std::uint32_t producer = sim::kNoTarget,
                        int minerals = 0, int gas = 0);

    using AiResearchPlan = app::AiResearchPlan;
    void enable_ai_research(std::vector<AiResearchPlan> plans) { ctx_.match.ai_research() = std::move(plans); }
    const std::vector<std::string>& researched(int player) const;
    int research_in_progress() const;

    void enable_larva(const data::Catalog& cat);

    void register_creep_masks(const data::Catalog& cat);
    void bind_actor_rules(const data::Catalog& cat);

    void enable_collapsible_debris(const data::Catalog& cat);

    void enable_broodlings(const data::Catalog& cat);

    void enable_interceptors(const data::Catalog& cat);

    void enable_novas(const data::Catalog& cat);

    void enable_ai_casting(const data::Catalog& cat,
                           const std::vector<std::pair<std::string, std::string>>& regs);

    int enable_ai_casting_from_roster(const data::Catalog& cat);
    void enable_ai_tech_gate(const data::Catalog& cat);
    void set_train_gate_strict(bool on) { order_rules_.train_gate_strict = on; }
    std::string train_ability_listed(std::uint32_t producer, const std::string& unit_id, bool at_site) const {
        return order_rules_.train_ability_listed(ctx_, producer, unit_id, at_site);
    }
    void set_ai_stock_gas(bool on);
    void set_ai_macro(bool pending_per_trainer, bool supply_ahead, bool tech_counts_sites, bool extra_producers, bool alt_fallback,
                      bool gas_orphans_mine) {
        for (auto& a : ctx_.match.ais())
            if (a) {
                a->set_gas_orphans_mine(gas_orphans_mine);
                a->set_alt_fallback(alt_fallback);
                a->set_pending_per_trainer(pending_per_trainer);
                a->set_supply_ahead(supply_ahead);
                a->set_tech_counts_sites(tech_counts_sites);
                a->set_extra_producers(extra_producers);
            }
    }
    void set_ai_close_out(bool multi_expand, bool larva_macro, bool hunt, bool respect_evict, bool gather_needs_dropoff) {
        for (auto& a : ctx_.match.ais())
            if (a) {
                a->set_multi_expand(multi_expand);
                a->set_larva_macro(larva_macro);
                a->set_hunt(hunt);
                a->set_respect_evict(respect_evict);
                a->set_gather_needs_dropoff(gather_needs_dropoff);
            }
        ctx_.match.ai_inject() = larva_macro;
    }
    void set_hunt_gas(bool on);
    void set_worker_transfer(bool on);
    void set_ai_seal_guard(bool on) {
        for (auto& a : ctx_.match.ais())
            if (a) a->set_seal_guard(on);
    }
    void set_ai_site_phase(bool on) {
        for (auto& a : ctx_.match.ais())
            if (a) a->set_site_phase(on);
    }
    int workers_transferred() const {
        int n = 0;
        for (const auto& a : ctx_.match.ais())
            if (a) n += a->workers_transferred();
        return n;
    }
    bool ai_hunt_point_near(sim::Fixed x, sim::Fixed y) const {
        for (const auto& a : ctx_.match.ais())
            if (a && a->hunt_point_near(x, y)) return true;
        return false;
    }
    void set_hall_needs_builder(bool on) {
        order_rules_.hall_needs_builder = on;
        for (auto& a : ctx_.match.ais())
            if (a) a->set_hall_builder(on);
    }
    int ai_injects() const { return ctx_.ai_injects; }
    const ai::MeleeAI* ai_of(int p) const { return p >= 0 && std::size_t(p) < ctx_.match.ais().size() ? ctx_.match.ais()[std::size_t(p)].get() : nullptr; }
    ai::MeleeAI* ai_of(int p) { return p >= 0 && std::size_t(p) < ctx_.match.ais().size() ? ctx_.match.ais()[std::size_t(p)].get() : nullptr; }
    Match& match() { return ctx_.match; }
    MatchRules& match_rules() { return rules_; }
    bool ai_paused() const { return ctx_.ai_paused; }
    void wire_addon_bodies();

    bool toggle_autocast(std::uint32_t unit, const std::string& abil_id);
    bool script_card_autocast(std::uint32_t unit, const std::string& abil, bool on);
    bool act(ClientAction a);
    bool run_action(std::int32_t player, const ClientAction& a);
    bool route_action() const;
    bool autocast_state(std::uint32_t unit, const std::string& abil_id);
    float card_cooldown_shown(const std::string& abil_id) const;

    bool human_cast(const std::string& abil_id, std::uint32_t target_id);
    int human_cast_instant(const std::string& abil_id);
    bool human_cast_by(const std::string& abil_id, std::uint32_t caster);
    const char* player_order_refusal(int player, const std::vector<std::uint32_t>& units) const;
    void set_group_self_cast(bool on) { order_rules_.group_self_cast = on; }
    void set_group_cast_cell(bool on) { group_cast_cell_ = on; }
    void set_best_unit_pick(bool on) { order_rules_.best_unit_pick = on; }
    void set_best_unit_target_pick(bool on) { best_unit_target_pick_ = on; }
    void set_every_unit_target_cast(bool on) { every_unit_target_cast_ = on; }
    std::vector<std::pair<std::uint32_t, std::string>> group_cell_casters(const std::string& abil_id) const;
    bool ability_best_unit(const std::string& abil_id) const;
    std::vector<std::uint32_t> best_unit_target_casters(const std::string& abil_id, sim::Fixed tx, sim::Fixed ty) const;
    std::vector<std::uint32_t> every_unit_target_casters(const std::string& abil_id) const;
    bool human_cast_target(const std::string& abil_id, std::uint32_t target_id);
    bool human_cast_point(const std::string& abil_id, sim::Fixed px, sim::Fixed py);
    void set_placement_ghost(const std::string& unit_id, sim::Fixed x, sim::Fixed y, bool rules_ok,
        bool append = false) {
        armed_.set_ghost(ctx_, camera_, unit_id, x, y, rules_ok, append);
    }
    std::string land_addon_unit(std::uint32_t id) const {
        return OrderRules::land_addon_unit(ctx_, id);
    }
    void clear_placement_ghost() { armed_.ghost.active = false; }
    std::size_t placement_ghost_cells(std::size_t* green = nullptr) const {
        if (green) {
            *green = 0;
            for (char c : armed_.ghost.cell_ok) *green += c ? 1u : 0u;
        }
        return armed_.ghost.cells.size();
    }
    std::string card_unit_id(const sim::Unit& u) const {
        return order_rules_.card_unit_id(ctx_, u);
    }
    std::string cocoon_unit(const sim::Unit& u) const {
        return order_rules_.cocoon_unit(ctx_, u);
    }
    std::string cocoon_of(const sim::Unit& u) const {
        return order_rules_.cocoon_of(ctx_, u);
    }
    const data::Catalog* catalog() const { return cat_; }
    bool land_site(std::uint32_t id, sim::Fixed& x, sim::Fixed& y) const {
        return OrderRules::land_site(ctx_, camera_, id, x, y);
    }
    using PaneQueueSlot = HudQueueSlot;
    std::vector<PaneQueueSlot> pane_queue(std::uint32_t sel) const;
    bool morph_blocks_queue(std::uint32_t id) const { return order_rules_.morph_blocks_queue(ctx_, id); }
    bool human_cancel_morph(const std::string& morph_abil);
    bool human_halt_build(const std::string& abil);
    std::uint32_t place_charged_build(std::uint32_t caster, sim::Fixed x, sim::Fixed y);
    bool human_cancel_effect(const std::string& abil);
    bool effect_cancel_live(std::uint32_t id) const {
        return OrderRules::effect_cancel_live(ctx_, id);
    }
    bool morph_start_blocked(std::uint32_t id, const std::string& morph_abil) const {
        return OrderRules::morph_start_blocked(ctx_, id, morph_abil);
    }
    std::string effect_doodad_model_id(std::size_t i) const { return i < scene_.effect_doodads.size()
        ? scene_.effect_doodads[i].model_id : std::string(); }
    std::vector<AbilityCardEntry> selection_ability_entries() const;

    std::vector<AbilityCardEntry> selection_card_abilities();

    struct TrainCardEntry {
        int slot = -1;
        int card = 0;
        std::string icon;
        std::string name;
        std::string hotkey;
        std::uint32_t producer = sim::kNoTarget;
        std::string unit;
        int minerals = 0, gas = 0;
        int count = 1;
        sim::Fixed time;
        bool requirement_met = true;
        bool tech_met = true;
        bool warp = false;
        double warp_charge = 0;
        float cooldown = 0.0f;
        int charges = -1;
    };
    bool human_train(std::uint32_t producer, const std::string& unit_id);
    std::vector<std::uint32_t> producers_by_queue(std::uint32_t first) const;
    std::uint32_t group_train_taker(std::uint32_t lead, const std::string& ability, const std::string& unit) const;
    std::uint32_t group_warp_taker(std::uint32_t lead, const std::string& ability, const std::string& unit) const;
    std::uint32_t armed_warp_gate() const;
    bool research_unpowered(std::uint32_t id, const std::string& ability) const;
    bool group_research_open(std::uint32_t lead, const std::string& ability) const;
    bool refuse_supply(const std::string& unit, int count = 1);
    bool human_warp_train(std::uint32_t producer, const std::string& unit_id, sim::Fixed tx,
                          sim::Fixed ty);
    std::vector<TrainCardEntry> selection_train_card();

    struct BuildCardEntry {
        int slot = -1;
        std::string icon;
        std::string name;
        std::string hotkey;
        std::uint32_t worker = sim::kNoTarget;
        std::string unit;
        int minerals = 0, gas = 0;
        sim::Fixed time;
        bool is_gas = false;
        bool requirement_met = true;
        bool tech_met = true;
        int card = 0;
    };
    bool human_build(std::uint32_t worker, const std::string& structure_unit_id);
    bool human_land_addon(std::uint32_t host, sim::Fixed x, sim::Fixed y, const std::string& addon);
    bool human_relocate_addon(std::uint32_t host, sim::Fixed x, sim::Fixed y, const std::string& addon);
    std::vector<BuildCardEntry> selection_build_card();

    std::vector<BuildCardEntry> selection_build_products() const { return selection_build_entries(); }

    int card_page() const { return armed_.card_page; }
    void set_card_page(int page) { armed_.card_page = page < 0 ? 0 : page; }
    int card_page_of_submenu(const std::string& card_id) const;
    bool lead_authors_card_page(int page) const;

    struct SubmenuCardEntry {
        int slot = -1;
        int target_page = 0;
        std::string icon;
        std::string hotkey;
        std::string name;
    };
    struct CardLayout {
        CommandCard card;
        std::vector<BuildCardEntry> builds;
        std::vector<AbilityCardEntry> abilities;
        std::vector<TrainCardEntry> trains;
        std::vector<SubmenuCardEntry> submenus;
    };
    CardLayout command_card_layout();

    bool human_morph(std::uint32_t caster, const std::string& morph_abil);
    bool script_ability_order(std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target, bool has_point,
                              sim::Fixed px, sim::Fixed py, bool queued);
    bool script_command_open(std::uint32_t id, const std::string& abil, const std::string& command) const; bool script_order_lacks(std::uint32_t id, const std::string& abil, int cmd) const;
    bool script_order_classes_old() const;
    bool script_order_rules_old() const;
    void set_first_script_orders(bool on, bool player_roads = true);
    void script_order_released(std::uint32_t id) { script_orders_.release(id); }
    bool script_actor_message(std::uint32_t id, const std::string& actor, const std::string& message) {
        return actor.compare(0, 2, "::") == 0 ? scene_.fx_host.ref_send(actor, id, message) : script_actors_.message(ctx_, id, actor, message);
    }
    bool script_type_anims(const std::map<std::string, std::vector<std::pair<std::string, bool>>>& all) {
        return script_actors_.type_anims(ctx_, scene_, all);
    }
    void reset_type_anims() { script_actors_.reset_type_anims(ctx_); }
    void allow_story_picks(Control& ctrl) const;
    std::uint64_t script_point_create(const std::string& model) {
        return script_actors_.point_create(ctx_, scene_, model);
    }
    bool script_point_send(std::uint64_t id, const std::string& message) {
        return script_actors_.point_send(ctx_, scene_, id, message);
    }
    std::size_t script_doodad_message(const std::vector<int>& ids, const std::string& message) {
        return sound_.stop_event_sounds(message), script_actors_.doodad_message(ctx_, scene_, ids, message);
    }
    int human_morph_selection(const std::string& morph_abil);
    int run_morph_autocast() { return order_rules_.run_morph_autocast(ctx_); }
    bool morph_command_allowed(std::uint32_t body, const std::string& morph_abil) const {
        return order_rules_.morph_command_allowed(ctx_, body, morph_abil);
    }
    std::string morph_ability_of(std::uint32_t id) const {
        const auto it = order_rules_.kept.morph_abil.find(id);
        return it != order_rules_.kept.morph_abil.end() && world_.is_morphing(id) ? it->second : std::string();
    }
    bool human_merge();

    bool human_toggle_cloak(const std::string& abil_id, const std::string& command);
    bool toggle_plain_behavior(const std::string& abil_id, const std::string& command);
    bool human_toggle_weapon(const std::string& abil_id, const std::string& command);
    bool human_toggle_creep(const std::string& abil_id, const std::string& command);

    bool human_salvage(const std::string& abil_id);
    std::vector<std::string> unit_attribute_names(const sim::Unit& u);
    std::unordered_map<std::string, std::vector<std::string>> attribute_names_;
    bool human_arm_hangar(const std::string& abil_id);
    bool toggle_hangar_auto_build(const std::string& abil_id);
    bool hangar_auto_build_shown(const std::string& abil_id) const;
    bool human_research(const std::string& abil_id, const std::string& index, std::uint32_t producer);
    bool human_siege_defender(std::uint32_t caster, sim::Fixed cx, sim::Fixed cy);

    void begin_ability_cast(const std::string& abil_id, const std::string& command) {
        armed_.cast_abil = abil_id;
        armed_.cast_cmd = command;
    }
    bool has_pending_ability_cast() const { return armed_.casting(); }
    void cancel_ability_cast() { armed_.cancel_cast(); }
    CastPolicy* cast_policy() const { return cast_policy_.get(); }
    std::string ability_name(std::uint32_t effect) const;
    static bool card_refusal_old() {
        static const bool v = std::getenv("OMC_CARD_REFUSAL_OLD") != nullptr;
        return v;
    }
    static bool card_unit_allow_old() {
        static const bool v = std::getenv("OMC_CARD_UNIT_ALLOW_OLD") != nullptr;
        return v;
    }
    bool card_unit_allowed(const std::string& unit) const {
        return card_unit_allow_old() || world_.unit_allowed(cfg_.human_player, unit);
    }
    bool refuse_cost(int minerals, int gas);
    static bool card_queue_old() {
        static const bool v = std::getenv("OMC_CARD_SHIFT_QUEUE_OLD") != nullptr;
        return v;
    }
    std::vector<std::uint32_t> defer_busy(const std::vector<std::uint32_t>& ids, const std::string& cmd, bool shift);
    void run_deferred(std::uint32_t id, const std::string& cmd);
    static bool card_queue_rest_old();
    bool defer_at(std::uint32_t id, const std::string& cmd, sim::Fixed x, sim::Fixed y, bool shift);
    bool issue_deferred(std::uint32_t id, const std::string& cmd, sim::Fixed x, sim::Fixed y);
    bool run_deferred_action(const ClientAction& a);
    std::string card_toggle_verb(const std::string& abil) const;
    bool queue_card_ability(const std::string& abil, const std::string& command, bool shift);
    bool lift_now(std::uint32_t id);
    bool human_return_cargo(std::uint32_t worker);
    void run_card_deferred(std::uint32_t id, const std::string& verb, std::string arg);
    void begin_root_walk(std::uint32_t id, const std::string& abil, sim::Fixed x, sim::Fixed y);
    void sync_root_holds();
    std::vector<sim::Order> drawn_orders(std::uint32_t id) const;
    bool refuse_ability_press(const AbilityCardEntry& e, float cell_cooldown);
    static bool cast_queue_old() {
        static const bool v = std::getenv("OMC_CAST_QUEUE_OLD") != nullptr;
        return v;
    }
    bool cast_queue_now(const std::string& abil_id) const {
        return armed_.cast_queued && cast_policy_ && !cast_policy_->ability_flag(abil_id, "Transient");
    }
    bool cast_pending_at_target(std::uint32_t target_id, bool queued = false) {
        if (armed_.cast_abil.empty()) return false;
        const bool queue = queued && !cast_queue_old();
        armed_.cast_queued = queue;
        const bool ok = human_cast_target(armed_.cast_abil, target_id);
        armed_.cast_queued = false;
        if (ok && queue) armed_.cast_shift_kept = true;
        else if (ok) cancel_ability_cast();
        return ok;
    }
    bool cast_pending_at_point(sim::Fixed px, sim::Fixed py, bool queued = false) {
        if (armed_.cast_abil.empty()) return false;
        const bool queue = queued && !cast_queue_old();
        armed_.cast_queued = queue;
        const bool ok = human_cast_point(armed_.cast_abil, px, py);
        armed_.cast_queued = false;
        if (ok && queue) armed_.cast_shift_kept = true;
        else if (ok) cancel_ability_cast();
        return ok;
    }
    bool is_nova_cast(std::uint32_t caster, const std::string& abil) const {
        if (scene_.nova_ability_by_unit.empty() || caster >= world_.units().size()) return false;
        auto it = scene_.nova_ability_by_unit.find(world_.units()[caster].catalog_id);
        return it != scene_.nova_ability_by_unit.end() && it->second == abil;
    }

    OrderLog current_replay_log() const;
    OrderLog replay_log_head(const std::vector<TimedOrder>*& live);
    void set_replay_meta(std::string map_id, std::vector<std::int32_t> races, std::vector<std::int32_t> teams = {},
                         std::vector<std::int32_t> controllers = {}, bool any_start_pair = false,
                         std::vector<std::int32_t> colours = {}) {
        replay_.log.any_start_pair = any_start_pair;
        replay_.log.map_id = std::move(map_id);
        replay_.log.player_races = std::move(races);
        replay_.log.player_teams = std::move(teams);
        replay_.log.player_controllers = std::move(controllers);
        replay_.log.player_colours = std::move(colours);
    }
    void set_replay_players(std::vector<std::string> names, std::int32_t recorder_seat) {
        replay_.log.player_names = std::move(names);
        replay_.log.recorder_seat = recorder_seat;
    }

    void begin_replay(const OrderLog& log);
    bool replay_active() const { return replay_drive_; }
    static bool replay_seek_old();
    bool replay_seek(int tick);
    bool replay_seeking() const { return replay_.seek_target >= 0; }
    int replay_seek_target() const { return replay_.seek_target; }
    float replay_seek_progress() const;
    int take_replay_reload() { return std::exchange(replay_.reload, -1); }
    const OrderLog& replay_source() const { return replay_.source; }
    ReplayStates& replay_states() { return replay_.states; }
    void set_replay_view(int player);
    void hold_touch(bool on, bool window = false) { (window ? pointer_.touch_covered : pointer_.touch_held) = on; }
    int replay_view() const { return replay_.view; }

    void note_view(OrderLog& log) const;
    void restore_view(const OrderLog& log);
    void resume_live();
    void start_mission_record(MissionRecord record, bool feed);
    void finish_mission_feed();
    void drop_mission_record() { replay_.log.has_mission = mission_view_.feed = false; }
    bool has_mission_record() const { return replay_.log.has_mission; }
    const MissionSample& mission_sample(int tick);
    bool script_speed() const;
    void take_speed(int index);
    void take_script_speed(int index);
    void settings_speed(GameClock::Speed s, bool only_note = false);
    bool mission_input(const MissionInput& in);
    bool begin_fast_replay();
    bool fast_replay(int max_ticks, ReplayTrace* trace = nullptr);
    void end_fast_replay();
    LogRecorder* order_recorder() const { return ctx_.match.recorder(); }
    int replay_total_ticks() const { return replay_.total; }
    ReplayTrace run_replay_to_end();
    bool replay_diverged() const { return replay_.diverged; }

    MatchResult::Outcome outcome() const { return outcome_; }
    void surrender(int player);
    void leave_match();
    bool viewer_defeated() const;
    void set_stalemate(sim::Fixed test_s, sim::Fixed warning_s) {
        stalemate_ticks_ = int(((test_s + warning_s) * sim::Fixed::from_int(sim::World::kTicksPerSecond)).round());
    }
    int stalemate_ticks() const { return stalemate_ticks_; }

    void build_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);

    std::optional<TooltipInfo> hovered_card_tooltip(std::uint32_t view_w, std::uint32_t view_h,
                                                    float mx, float my,
                                                    const ConsolePanel* console = nullptr);

    bool step(const render::InputState& in, float dt_ms,
              std::vector<render::SceneInstance>& scene, render::Camera& cam);

    void attach_net(NetPlay* net);
    NetPlay* net() const { return net_; }
    struct NetExitRow {
        std::int32_t player;
        NetExit how;
        std::int32_t tick;
        double at_ms;
    };
    double clock_ms() const { return clock_ms_; }

    int objectives_bottom() const { return mission_view_.objectives_bottom; }
    void set_mission_text(std::function<MissionText(int)> f) { mission_view_.text = std::move(f); }
    void set_tick_hook(std::function<void(int)> f) { mission_view_.tick_hook = std::move(f); }
    bool presentation_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool console, bool over_portrait = false);
    void set_mission_presentation(const MissionPresentation& p);
    void set_cinematic_skip(std::function<bool()> f) { mission_view_.cinematic_skip = std::move(f); }
    void set_conversation_probe(std::function<bool()> f) { mission_view_.conversation_probe = std::move(f); }
    int play_script_voice(const std::string& sound, const std::vector<MeleeAudio::SoundRead>& reads) { return sound_.play_line(sound, reads); }
    void play_script_sounds(const campaign::ScriptSounds& sounds, int player,
                            const std::function<std::vector<MeleeAudio::SoundRead>(const std::string&, int)>& reads, bool running = true);
    bool set_story_scene(const std::vector<std::uint8_t>& xml), build_story_scene(const struct StoryFile& file);
    void want_story_scene(std::vector<std::vector<std::uint8_t>> files, std::function<std::vector<std::vector<std::uint8_t>>()> read = {});
    bool settle_story_scene(bool late = false), scene_units_ready(bool in_time), hold_for_models(), held_by_models(), held_frame(const render::InputState& in, float dt_ms);
    void clear_story_scene();
    void set_story_scene_time(double ms);
    bool script_attach_point(std::uint32_t unit, const std::string& name, double out[3]);
    bool story_scene_shown() const { return story_scene_ != nullptr; }
    std::size_t story_scene_actors() const;
    void story_scene_frame(float dt_ms, float aspect, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    MatchSound& script_sound() { return sound_; }
    MissionHooks& mission_hooks() { return mission_view_.hooks; }
    int human_player() const { return cfg_.human_player; }
    void set_outcome(MatchResult::Outcome o);
    void focus_camera(float x, float y) { camera_.control.focus = {x, y, ground_z_at(x, y)}; }
    bool mission() const { return cfg_.mission; }
    sim::World& world() { return world_; }
    const sim::World& world() const { return world_; }
    using Corpse = MatchScene::Corpse;
    const std::vector<Corpse>& corpses() const { return scene_.corpses; }
    using DeathSplat = MatchScene::DeathSplat;
    const std::vector<DeathSplat>& death_splats() const { return scene_.death_splats; }
    static bool advance_corpse(Corpse& c, float dt_ms, bool dead_phase) {
        return MatchScene::advance_corpse(c, dt_ms, dead_phase);
    }
    const ArmedCommand::WarpGhost& warp_ghost() const { return armed_.warp_ghost; }
    std::string power_visual_actor(const std::string& unit_id) const {
        return scene_.power_visual_actor(ctx_, unit_id);
    }
    void arm_warp_placement(std::uint32_t gate, const std::string& unit_id) {
        armed_.warp = true;
        armed_.warp_gate = gate;
        armed_.warp_unit = unit_id;
    }
    const std::map<std::uint32_t, formats::Model>& splat_quads() const { return scene_.splat_quads; }
    using HudGroupButton = app::HudGroupButton;
    void set_control_group(int slot, const std::vector<std::uint32_t>& ids) { groups_.set(slot, ids); }
    std::vector<std::uint32_t> control_group(int slot) const { return groups_.recall(slot); }
    using HudAlertItem = app::HudAlertItem;
    using HudUnitPane = app::HudUnitPane;
    using HudHarvestLabel = app::HudHarvestLabel;
    using HudPortrait = app::HudPortrait;
    using HudPageButton = app::HudPageButton;
    int group_page() const { return group_page_; }
    std::string alert_sound_id(AlertKind kind, const std::string& alert_override = std::string()) const {
        return MatchSound::alert_sound_id(ctx_, human_race(), kind, alert_override);
    }
    using MusicState = MatchSound::MusicState;
    void start_music(const std::string& soundtrack_id) { sound_.start_music(ctx_, soundtrack_id); }
    bool set_script_music(const MatchSound::ScriptTrack& asked) { return sound_.set_script_music(ctx_, asked); }
    void start_race_music();
    const MusicState& music() const { return sound_.music; }
    bool script_music() const { return sound_.script_music; }
    std::string race_music_id(int race_index) const { return MatchSound::race_music_id(ctx_, race_index); }
    bool jump_to_last_alert();
    std::vector<EquipmentEntry> equipment_for(int player, const sim::Unit* body = nullptr) const;
    using CursorState = PointerInput::CursorState;
    CursorState cursor_state() const { return pointer_.cursor; }
    std::string cursor_id(CursorState s) const;
    int idle_worker_count() const;
    std::uint32_t select_next_idle_worker();
    std::vector<std::uint32_t> army_units() const;
    int army_unit_count() const { return int(army_units().size()); }
    std::vector<std::uint32_t> ready_warp_gates() const;
    int ready_warp_gate_count() const { return int(ready_warp_gates().size()); }

    bool audio_event_audible(const sim::Unit& u) const { return MatchSound::audible(ctx_, u); }
    const sim::ScanSweep& scan_sweep() const { return world_.scan_sweep(); }

    void set_speed(GameClock::Speed s) { ctx_.clock.set_speed(s); }
    void set_speed_lock(std::function<bool()> f) { speed_lock_ = std::move(f); }
    bool speed_locked() const { return speed_lock_ && !OMC_ENV_ONCE("OMC_SPEED_LOCK_OLD") && speed_lock_(); }
    void set_speed_floor(std::function<int()> f) { speed_floor_ = std::move(f); }
    int speed_floor() const { return speed_floor_ ? speed_floor_() : 0; }
    bool request_speed(GameClock::Speed s) {
        if (speed_locked() || int(s) < speed_floor()) return false;
        set_speed(s);
        return true;
    }
    GameClock::Speed speed() const { return ctx_.clock.speed(); }
    void set_paused(bool p) { ctx_.clock.set_paused(p); }
    void toggle_pause() { ctx_.clock.toggle_pause(); }
    bool paused() const { return ctx_.clock.paused(); }
    struct PauseRect { int x0, y0, x1, y1; };
    bool pause_menu_open() const { return pause_menu_open_; }
    void pause_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void set_shell_cover(bool menu, bool replay_banner) {
        shell_covers_menu_ = menu;
        shell_covers_replay_banner_ = replay_banner;
    }
    std::uint64_t standing_hud(std::uint32_t view_w, std::uint32_t view_h) const;
    const HudButtons& hud_buttons() const { return hud_buttons_; } const HudUiState& hud_ui() const { return hud_ui_; }
    std::array<float, 4> unit_team_colour(std::uint32_t id, bool selected = false) const;
    void publish_alliance_tint() const;
    void refresh_hud_buttons(std::uint32_t view_w, std::uint32_t view_h);
    bool room_view() const;
    void refresh_room_buttons(std::uint32_t view_w, std::uint32_t view_h);
    void tip_buttons_refresh(std::uint32_t view_w, std::uint32_t view_h);
    bool tip_on_button(const HudPress& p);
    void tips_draw(HudPass& pass);
    void tip_page_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void room_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool over_dialogs = false);
    float menu_bar_top() const;
    bool on_hud_button(const HudPress& press);
    bool unit_is_hero(const sim::Unit& u);
    void own_heroes(std::vector<std::uint32_t>& ids);
    bool select_hero(std::size_t index);
    void hero_buttons_refresh(std::uint32_t view_w, std::uint32_t view_h);
    void hero_buttons_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void hero_hotkey(const render::InputState& in);
    std::string hero_key(std::size_t index) const;
    void hud_dispatch_hotkeys(const render::InputState& in);
    void open_pause_menu();
    bool escape_closes_panel() const {
        const HudMenuUi& m = hud_ui_.menu;
        return pause_menu_open_ || m.help_open || m.social_open || m.chat_panel_open || m.message_log_open;
    }
    bool open_message_log();
    bool message_log_available() const;
    bool message_log_input(const render::InputState& in);
    void message_log_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void message_log_captions();
    void message_log_chat(int player, ChatRecipient to, const std::string& text);
    void message_log_forward();
    bool hud_menu_on_button(const HudPress& press);
    bool hud_minimap_on_button(const HudPress& press);
    bool hud_selection_on_button(const HudPress& press);
    bool hud_topbar_on_button(const HudPress& press);
    bool hud_chat_on_button(const HudPress& press);
    bool hud_chat_keys(const render::InputState& in);
    void hud_chat_send(int player, ChatRecipient to, const std::string& text);
    void hud_chat_tick(float dt_s);
    void hud_chat_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out,
                       const std::function<void(const IconAtlas::Icon&, int, int, int, int)>& blit);
    bool human_has_ally() const;
    void set_player_name(int player, const std::string& name);
    std::string chat_sender_name(int player) const;
    std::string player_name(int player) const {
        return player >= 0 && std::size_t(player) < player_names_.size() ? player_names_[std::size_t(player)] : std::string();
    }
    void name_mission_player(const OrderLog* saved, const std::string& profile);
    std::string chat_text(const char* key) const;
    bool heal_beam_drawn(std::uint32_t caster, std::uint32_t target) const {
        for (const MatchScene::BeamFx& b : scene_.beams)
            if (b.heal && b.attacker == caster && b.target == target && b.model) return true;
        return false;
    }
    void hud_ui_tick(float dt_s);
    void hud_menu_hotkeys(const render::InputState& in);
    bool hud_help_input(const render::InputState& in);
    void hud_help_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void menu_layers_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void hud_menu_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void mission_text_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool objectives = true);
    void mission_portrait_window(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const HudRect& r,
                                 const std::vector<MissionCaption>& captions);
    MissionPortraitImage mission_portrait_image(const MissionCaption& speaker, int w, int h);
    void ping_text_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void mission_marks_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void mission_subtitles(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const std::vector<MissionCaption>& captions);
    MissionPresentation& presentation_ = mission_view_.presentation;
    struct ScriptAudio;
    std::shared_ptr<StoryScene> story_scene_;
    bool run_mission_input(const MissionInput& in);
    void note_mission_input(const MissionInput& in);
    void apply_story_camera(float aspect);
    void mission_pointer_frame(const render::InputState& in, bool left_pressed);
    std::function<bool()> speed_lock_;
    std::function<int()> speed_floor_;
    bool hud_minimap_take_click(const render::InputState& in, bool have_point, float wx, float wy);
    void hud_minimap_apply(HudContent& content, MinimapBackdrop& backdrop);
    void steal_control_groups(int keep);
    std::vector<std::uint32_t> idle_workers() const;
    bool alert_recall();
    void pause_rects(std::uint32_t view_w, std::uint32_t view_h, PauseRect& resume, PauseRect& quit) const { pause_menu_rects(view_w, view_h, resume, quit); }
    struct PauseRects { PauseRect resume{}, quit{}, save{}, load{}, settings{}, pause{}, messages{}, achievements{}, restart{}, quit_campaign{}, levels{}; bool has_save = false, has_load = false, has_settings = false, has_pause = false, has_messages = false, has_achievements = false, has_end_rows = false; };
    enum class PauseRow { None, Achievements, Messages, Settings, Save, Load, Pause, Quit, Resume, Restart, QuitCampaign, Cancel, Levels };
    PauseRow pause_row_at(const render::InputState& in);
    bool pause_dialog_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void set_mission_match(bool on) { mission_view_.is_mission = on; }
    PauseRects pause_rects_all(std::uint32_t view_w, std::uint32_t view_h) const;
    void set_pause_actions(std::function<void()> on_save, std::function<void()> on_load) { on_save_ = std::move(on_save); on_load_ = std::move(on_load); }
    void set_pause_settings_action(std::function<void()> on_settings) { on_settings_ = std::move(on_settings); }
    void set_end_game_action(std::function<void(EndGameChoice)> on_end_game) { end_game_.choose = std::move(on_end_game); }
    bool end_game_menu() const;
    PauseQuitText pause_quit_text() const; PauseMenuState pause_state() const; EndPageItems end_items() const; EndGamePage& end_page() { return end_game_; }
    void set_pause_achievements_action(std::function<void()> on_achievements) { on_achievements_ = std::move(on_achievements); }
    const MeleeLayout& layout() const { return layout_; }
    const render::ActorDriver& actors() const { return scene_.driver; } const data::ActorCatalog* actor_catalog() const { return scene_.actors.get(); }
    const std::vector<uint32_t>& selection() const { return selection_; }
    bool geyser_covered(const sim::Unit& u) const;
    void set_selection(std::vector<uint32_t> sel) { selection_ = std::move(sel); armed_.card_page = 0; }
    const MessageLog& messages() const { return messages_; }
    void show_save_result(bool saved);
    void script_alert(const std::string& alert, const std::string& text, bool has_point, float x, float y, MsgZone zone = MsgZone::Alert);
    void script_alert_clear(const std::string& text, MsgZone zone = MsgZone::Alert);
    const sim::ScoreKeeper& score() const { return score_; }
    const StatLog& statistics() const { return replay_.statistics.log(); }
    const SelectionGroups& subgroups() const { return armed_.groups; }
    std::uint32_t cast_lead() const { return human_lead_caster(); }
    render::CameraControl& camera_control() { return camera_.control; }
    void set_ground_fog(bool on) { fog_view_.ground_on = on; }
    void set_reveal_map(bool on) { fog_view_.reveal = on; }
    void set_story_view(bool on) {
        mission_view_.story_view = on;
        if (on) fog_view_.reveal = true;
    }
    bool story_view() const { return mission_view_.story_view; }
    void set_story_camera(float x, float y, const std::vector<std::pair<std::string, float>>& values);
    void set_story_model_unit(std::uint32_t unit, const std::string& camera = std::string()) {
        mission_view_.story_model_unit = unit;
        mission_view_.story_model_name = camera;
        mission_view_.story_model_cam_set = false;
    }
    std::uint32_t story_model_unit() const { return mission_view_.story_model_unit; }
    const std::string& story_model_name() const { return mission_view_.story_model_name; }
    void set_story_model_camera(const render::Camera& cam) {
        mission_view_.story_model_cam = cam;
        mission_view_.story_model_cam_set = true;
    }
    const render::Camera* story_model_camera() const { return mission_view_.story_model_cam_set
        ? &mission_view_.story_model_cam : nullptr; }
    void set_fog_type(const std::string& id) { fog_view_.set_type(id); }
    bool reveal_map() const { return fog_view_.reveal; }
    MeleeAudio* audio() { return sound_.speaker.get(); }
    void set_sound_level(const std::string& category, float gain);
    void set_status_bar_mode(render::UnitOverlay::StatusBarOptions::Mode m) { hud_.bar_mode = m; } void set_flyer_helper(FlyerHelper::Show s) { scene_.flyer.option = s; }
    render::UnitOverlay::StatusBarOptions::Mode status_bar_mode() const { return hud_.bar_mode; }
    void set_keep_status_layer(bool keep) { hud_.keep_status_layer = keep; }
    const std::vector<std::uint8_t>& status_layer() const { return hud_.status_layer; }
    const render::FogField* ground_fog() const { return fog_view_.ground(camera_); }
    bool selection_centre(float& cx, float& cy) const {
        double sx = 0.0, sy = 0.0;
        int n = 0;
        for (std::uint32_t id : selection_) {
            if (id >= world_.units().size() || !world_.units()[id].alive) continue;
            sx += world_.units()[id].x.to_double();
            sy += world_.units()[id].y.to_double();
            ++n;
        }
        if (!n) return false;
        cx = float(sx / n);
        cy = float(sy / n);
        return true;
    }
    static constexpr int kHeroTapSlot = 1000;
    bool take_double_tap(int slot) {
        if (last_recall_slot_ == slot && clock_ms_ - last_recall_ms_ <= kDoubleClickMs) {
            last_recall_slot_ = -1;
            return true;
        }
        last_recall_slot_ = slot;
        last_recall_ms_ = clock_ms_;
        return false;
    }
    void recall_double_tap(int slot) {
        if (!take_double_tap(slot)) return;
        float cx = 0.0f, cy = 0.0f;
        if (control_group_center(groups_, slot, world_, cx, cy)) camera_.control.focus = {cx, cy, ground_z_at(cx, cy)};
    }
    const render::ActorDriver& driver() const { return scene_.driver; }
    float map_w() const { return camera_.map_w; }
    float map_h() const { return camera_.map_h; }
    const sim::VisionGrid& vision() const { return fog_view_.vision; }

    std::uint32_t spawn(sim::Unit proto, const std::string& token,
                        const formats::Model* model, sim::Fixed x, sim::Fixed y);
    bool debug_create(const std::string& unit_id, float x, float y, float facing = -1000.0f);
    bool debug_morph(const std::string& from_unit, const std::string& morph_abil);

    MeleeCommandContext command_context();

    void emit_scene(std::vector<render::SceneInstance>& scene);
    void emit_fog_snapshots(bool kept, std::vector<render::SceneInstance>& scene);

    const OrderCueState* order_cues() const { return cues_.get(); }
    const formats::Model* unit_ghost_model(const std::string& unit_id) const;

    void set_creep_diffuse(const std::string& rel_path) { fog_view_.creep_diffuse = rel_path; }
    const formats::Model& creep_model() const { return scene_.creep_model; }
    const render::FogField& creep_coverage() const { return scene_.creep_coverage; }

    using FogSnapshot = FogView::Snapshot;
    const std::unordered_map<std::uint32_t, FogSnapshot>& fog_snapshots() const { return fog_view_.snapshots; }
    const sim::CreepGrid& creep_seen() const { return fog_view_.creep_seen; }
    bool cloak_enemy_drawn(const sim::Unit& u) const { return scene_.cloak_enemy_drawn(ctx_, u); }
    double cloak_clock_ms() const { return scene_.cloak_clock_ms; }

   private:

   public:
    int human_race() const;

private:
    std::string human_gas_structure() const;
    std::string human_town_hall() const;
    bool human_is_protoss() const;
    int hall_race() const;
    void update_camera(const render::InputState& in, float dt_s);
    void aim_script_camera();
    struct TouchView;
    const render::InputState& touch_input(const render::InputState& in, render::InputState& out);
    const render::InputState* touch_keys_input(const render::InputState& in, render::InputState& out, bool on);
    float edge_margin() const { return pointer_.touch_on ? -1e9f : cfg_.edge_margin; }
    TouchControls touch_;
    struct PointerFrame {
        const render::InputState& in;
        const Control& ctrl;
        const ConsolePanel& console;
        HudRect minimap;
        bool info_off = false, card_off = false;
        bool over_minimap = false, over_bar = false;
        int hot_slot = -1;
        ScreenPoint at() const { return ScreenPoint{in.mouse_x, in.mouse_y}; }
        template <class Rect> bool over(const Rect& r) const {
            return in.mouse_x >= float(r.x0) && in.mouse_x < float(r.x1) && in.mouse_y >= float(r.y0) &&
                   in.mouse_y < float(r.y1);
        }
    };
    struct SmartTarget {
        std::uint32_t node = sim::kNoTarget, raw_node = sim::kNoTarget;
        std::uint32_t resume = sim::kNoTarget, transport = sim::kNoTarget, body = sim::kNoTarget;
        sim::Fixed gx, gy;
        bool have_point = false, enemy_under = false, raw_refused = false;
    };
    void handle_commands(const render::InputState& in, float aspect);
    int card_key_slot(const render::InputState& in); int pressed_key_slot(const render::InputState& in); void say_forbidden();
    void fixed_order_keys(const PointerFrame& f);
    void aim_build_ghost(const PointerFrame& f);
    void aim_warp_ghost(const PointerFrame& f);
    void aim_land_ghost(const PointerFrame& f);
    void aim_root_ghost(const PointerFrame& f);
    void aim_cast_cue(const PointerFrame& f);
    void look_at_minimap(float wx, float wy);
    bool drag_minimap_view(const PointerFrame& f);
    void minimap_point(const PointerFrame& f, float& wx, float& wy) const;
    bool ping_click(const PointerFrame& f);
    void minimap_click(const PointerFrame& f);
    void minimap_move(const PointerFrame& f);
    void release_drag(const PointerFrame& f);
    bool human_owns(std::uint32_t id) const;
    void select_under(const PointerFrame& f, bool marquee);
    bool keep_owned_selection(const PointerFrame& f, const std::vector<std::uint32_t>& before, bool marquee);
    void select_nearest(const PointerFrame& f);
    std::vector<std::uint32_t> same_type_on_screen(const PointerFrame& f, const sim::Unit& picked) const;
    void select_capped(std::vector<std::uint32_t> v);
    void add_same_type(const PointerFrame& f, std::vector<std::uint32_t> merged);
    void merge_selection(std::vector<std::uint32_t> merged, bool marquee);
    void select_twice(const PointerFrame& f);
    void select_neutral(const PointerFrame& f);
    void toggle_autocast_at(const PointerFrame& f);
    int command_cell_at(const PointerFrame& f) const;
    bool click_cargo(const PointerFrame& f);
    bool click_queue(const PointerFrame& f);
    bool click_group_pane(const PointerFrame& f);
    bool press_panel(const PointerFrame& f);
    void press_card_slot(const CardLayout& layout, int slot, bool shift);
    const data::CommandCardSlot* card_slot_source(int slot, const CommandButton& btn);
    void tell_mission_of_button(int slot, const CommandButton& btn);
    bool card_button_lit(int slot, const CommandButton& btn);
    CardSource card_source_;
    void disarm_orders();
    void press_select_larva(std::uint32_t hall);
    void press_select_builder(std::uint32_t builder);
    bool press_cancel();
    bool cancel_eggs();
    bool cancel_channels();
    void cancel_sites(std::uint32_t building);
    bool cancel_rooting();
    bool cancel_cocoons();
    bool press_ability(const CardLayout& layout, int slot, bool shift);
    bool press_liberator(const AbilityCardEntry& ab, bool shift);
    void liberator_to_air(bool shift);
    bool press_verb(const AbilityCardEntry& ab, bool shift);
    void press_morph(const std::string& ability, bool shift);
    void press_cast(const AbilityCardEntry& ab, bool shift);
    bool press_train(const CardLayout& layout, int slot); bool hire_spent(const TrainCardEntry& e);
    bool press_submenu(const CardLayout& layout, int slot);
    bool press_build(const CardLayout& layout, int slot);
    void press_order_button(int ability, bool shift);
    void press_defender();
    void press_burrow(bool down, bool shift);
    void press_lift_off(bool shift);
    void press_depot(bool lower, bool shift);
    void press_land();
    void press_unload_all(bool shift);
    void click_ground(const PointerFrame& f);
    void click_warp(const PointerFrame& f);
    void click_build(const PointerFrame& f);
    void click_refinery(const PointerFrame& f);
    void click_root(const PointerFrame& f);
    void click_defender(const PointerFrame& f);
    void click_land(const PointerFrame& f);
    void click_unload(const PointerFrame& f);
    void click_order(const PointerFrame& f);
    void click_cast(const PointerFrame& f);
    void find_smart_node(SmartTarget& t) const;
    std::uint32_t smart_halted_site(const SmartTarget& t) const;
    std::uint32_t smart_transport(const SmartTarget& t) const;
    bool refuse_raw_node(const PointerFrame& f);
    SmartTarget smart_target(const PointerFrame& f);
    std::vector<std::uint32_t> smart_rally(const SmartTarget& t, bool queued);
    void smart_resume(std::uint32_t site);
    void smart_load(const PointerFrame& f, std::uint32_t transport);
    void smart_gather(const PointerFrame& f, std::uint32_t node);
    void smart_move(const PointerFrame& f, const std::vector<std::uint32_t>& producers);
    void trace_smart(const PointerFrame& f, const SmartTarget& t, std::size_t producers) const;
    void smart_click(const PointerFrame& f);
    void drop_shift_modes(const render::InputState& in);
    bool cancel_armed_by_right(const PointerFrame& f);
    bool on_minimap(const PointerFrame& f) const;
    bool selection_controlled() const;
    PointerFrame pointer_frame(const render::InputState& in, const Control& ctrl, const ConsolePanel& console);
    bool cancel_pending_modal();
    void pause_menu_rects(std::uint32_t view_w, std::uint32_t view_h, PauseRect& resume,
                          PauseRect& quit) const;
    void snapshot_positions(std::vector<render::Vec3>& out) const;
    void rebuild_subgroups() { armed_.rebuild_groups(ctx_, layout_.unit_type); }
    void warm_selection_assets(std::uint32_t view_w, std::uint32_t view_h);
    std::vector<std::uint32_t> subgroup_ordered_selection() const { return armed_.ordered_selection(ctx_); }
    std::uint32_t human_lead_caster() const;
    data::TechState human_tech_state(std::uint32_t producer = sim::kNoTarget) const {
        return tech_state_of(cfg_.human_player, producer);
    }
    data::TechState tech_state_of(int player, std::uint32_t producer = sim::kNoTarget) const {
        return order_rules_.tech_state_of(ctx_, player, producer);
    }

    const std::string& behavior_id_of_tag(std::uint32_t tag) const {
        return order_rules_.behavior_id_of_tag(ctx_, tag);
    }
    std::vector<SubmenuCardEntry> merge_selection_submenus(CommandCard& card);
    CommandCard compose_command_card(std::vector<BuildCardEntry>& builds,
                                     std::vector<AbilityCardEntry>& abils,
                                            std::vector<TrainCardEntry>& trains, std::vector<SubmenuCardEntry>& submenus);
    std::vector<AbilityCardEntry> merge_selection_abilities(CommandCard& card) const;
    bool ability_off(std::uint32_t id, const std::string& ability) const { return OrderRules::ability_off(ctx_, id, ability); }
    void grey_abilities_off(CommandCard& card, const std::vector<AbilityCardEntry>& abils) const;
    bool unit_refuses(std::uint32_t id, const ClientAction& a) const;
    bool unpowered_offer_blocked(std::uint32_t id, const std::string& ability) const {
        return OrderRules::unpowered_offer_blocked(ctx_, id, ability);
    }
    double folded_train_time(const std::string& ability, const std::string& command,
                             double base) const {
        return OrderRules::folded_train_time(ctx_, cfg_.human_player, ability, command, base);
    }

    std::vector<TrainCardEntry> selection_train_entries() const;
    void wire_restocks();
    int restock_selection(const std::string& abil_id);
    void mark_restocks(std::uint32_t lead, std::vector<AbilityCardEntry>& entries) const;
    void mark_spent(std::vector<AbilityCardEntry>& entries) const;
    std::vector<TrainCardEntry> merge_selection_train(CommandCard& card) const;
    std::vector<BuildCardEntry> selection_build_entries() const;
    std::vector<BuildCardEntry> merge_selection_build(CommandCard& card) const;
    std::uint32_t selected_training_producer() const;
    std::vector<std::uint32_t> selected_cancel_eggs() const;
    std::uint32_t selected_constructing_building() const;
    std::uint32_t selected_liberator() const;
    std::uint32_t selected_liberator_ag() const;
    std::vector<std::uint32_t> selected_merge_templar() const;
    std::vector<std::uint32_t> selected_burrowers(bool burrowed) const;
    bool burrow_command_allowed(std::uint32_t id) const;
    bool liftoff_busy(std::uint32_t id) const;
    std::uint32_t selected_liftoff_structure(bool flying) const;
    std::uint32_t selected_depot(bool lowered) const;
    std::uint32_t selected_loaded_transport() const;

    MatchContext ctx_;
    CameraRig camera_;
    OrderRules order_rules_;
    ScriptOrders script_orders_;
    ReplaySession replay_;
    ArmedCommand armed_;
    HudView hud_;
    PointerInput pointer_;
    using ScriptMergeWait = ScriptOrders::ScriptMergeWait;
    using RootWalk = OrderRules::RootWalk;
    using DefenderApproach = OrderRules::DefenderApproach;
    using TrainEv = OrderRules::TrainEv;
    using QueuedBuild = OrderRules::QueuedBuild;
    using GateTech = OrderRules::GateTech;
    MissionView mission_view_;
    RoomFloor room_floor_;
    MatchScene scene_;
    ScriptActors script_actors_;
    FogView fog_view_;
    MeleeGameConfig& cfg_ = ctx_.cfg;
    struct ClientRules final : MatchRules {
        explicit ClientRules(MeleeGame& game) : g(game) {}
        MeleeGame& g;
        void on_start_grants() override;
        void before_world() override;
        void deferred(std::uint32_t id, const std::string& cmd) override;
        void after_world() override;
        void after_research() override;
        void end_of_tick() override;
    };
    ClientRules rules_{*this};
    sim::World& world_ = ctx_.world;
    void note_speed(OrderLog& log) const;
    bool& replay_drive_ = ctx_.match.replay_drive();
    void finish_replay();
    struct ReplayState;
    struct ReplaySeat {
        explicit ReplaySeat(MeleeGame& g) : slot(g.cfg_.human_player), was(slot) {
            if (g.replay_drive_ && !replay_seek_old()) slot = g.replay_.seat;
        }
        ~ReplaySeat() { slot = was; }
        ReplaySeat(const ReplaySeat&) = delete;
        ReplaySeat& operator=(const ReplaySeat&) = delete;
        int& slot;
        int was;
    };
    void replay_look_at(int player);
    void show_replay_fog(int player);
    bool model_can_wait(const std::string& id, float x, float y) const {
        return scene_.model_can_wait(ctx_, camera_, mission_view_.story_view, id, x, y);
    }
    void pose_replay_snapshot(std::uint32_t id, const RememberedBuilding& u, FogSnapshot& s);
    static std::uint64_t creep_seen_dims(const sim::CreepGrid& live, const sim::VisionGrid& vision) { return FogView::dims_of(live, vision); }
    int result_seat() const;
    void begin_jump_sound();
    void end_jump_sound();
    void start_replay_control();
    void keep_replay_state();
    void restore_replay_state(const ReplayState& s);
    void replay_look();
    void replay_tick();
    bool run_replay_seek(double budget_ms);
    void start_view_over();
    void observe_score();
    void watch_statistics();
    void feed_replay(ReplayPhase phase);
    void apply_replay_order(const TimedOrder& t);
    bool proto_at_level(sim::Unit& proto) const { return ReplaySession::proto_at_level(ctx_, proto); }
    bool launch_nova(std::uint32_t caster, sim::Fixed x, sim::Fixed y);
    Match::Localized localize_command(std::int32_t player, TimedOrder& t);
    bool localize_train(std::int32_t player, TimedOrder& t) const;
    bool localize_build(std::int32_t player, TimedOrder& t) const;
    bool execute_charged_build(std::int32_t player, const TimedOrder& t);
    struct NetBinding;
    struct NetBuild {
        std::uint32_t worker;
        int minerals;
        int gas;
    };
    bool net_step(float dt_ms);
    bool net_menu_frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene,
                        render::Camera& cam);
    void net_toggle_pause();
    bool net_quit();
    bool net_build_sent(std::uint32_t worker) const;
    int net_build_minerals() const;
    int net_build_gas() const;
    bool net_send_charged_build(std::uint32_t caster, sim::Fixed x, sim::Fixed y);
    bool net_send_nova(std::uint32_t caster, sim::Fixed x, sim::Fixed y);
    NetPlay* net_ = nullptr;
    bool net_quit_ = false;
    std::vector<NetBuild> net_builds_;
    std::vector<NetExitRow> net_exits_;
    void snap_build_site(sim::Fixed& wx, sim::Fixed& wy) const { armed_.snap_site(ctx_, wx, wy); }
    bool pending_site_clear(sim::Fixed wx, sim::Fixed wy) const {
        static const bool kBuildClickGridOld = std::getenv("OMC_BUILD_CLICK_GRID_OLD") != nullptr;
        return armed_.site_clear(ctx_, camera_, wx, wy, !kBuildClickGridOld);
    }
    bool on_live_gas_node(sim::Fixed wx, sim::Fixed wy) const { return ArmedCommand::on_live_gas(ctx_, wx, wy); }

    render::ActorDriver& driver_ = scene_.driver;
    std::unique_ptr<CastPolicy>& cast_policy_ = ctx_.casts;
    const data::Catalog*& cat_ = ctx_.cat;
    const std::vector<std::pair<std::string, std::string>>& upgrade_model_swaps(const std::string& unit_id) const {
        return scene_.upgrade_model_swaps(unit_id);
    }
    void build_actor_catalog(const data::Catalog& cat);
    void update_cursor(const render::InputState& in, Control& ctrl);
    std::vector<HudGroupButton>& hud_group_buttons_ = hud_.group_buttons;
    HudButtons hud_buttons_;
    std::vector<std::uint32_t> hud_heroes_;
    double hud_heroes_ms_ = -1.0;
    std::size_t hud_heroes_units_ = 0;
    std::unordered_map<std::string, bool> hero_types_;
    HudRect& hud_empty_group_tab_ = hud_.empty_group_tab;
    HudUiState hud_ui_;
    int& group_page_ = hud_.group_page;
    std::vector<std::uint32_t>& hud_group_pane_ids_ = hud_.group_pane_ids;
    std::vector<HudPageButton>& hud_page_buttons_ = hud_.page_buttons;
    const render::InputState& chat_input(const render::InputState& in_arg, const render::InputState& in_unchatted,
        bool input_locked, render::InputState& chat_in);
    void drop_hidden_from_selection();
    void menu_keys(const render::InputState& in, bool input_locked);
    bool pause_menu_frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene,
        render::Camera& cam);
    void frame_first_view(float aspect);
    void production_keys(const render::InputState& in, const MeleePlayerLayout& pl);
    void start_queued_builds();
    void group_hotkeys(const data::StringTable& hk, const render::InputState& kin);
    void selection_hotkeys(const render::InputState& in);
    void selection_digits(const render::InputState& in);
    void view_hotkeys(const data::StringTable& hk, const render::InputState& in);
    bool time_stopped() const;
    bool run_ticks(float dt_ms, bool sought);
    void report_alerts(float dt_s);
    void report_empty_nodes();
    void report_command_error();
    void bind_effect_host();
    void judge_match();
    void drain_train_events();
    MeleeLayout layout_;

    std::vector<std::uint32_t>& selection_ = ctx_.selection;
    float mouse_x_ = 0, mouse_y_ = 0;
    bool alt_held_ = false;
    std::vector<float>& status_trail_life_ = hud_.trail_life;
    std::vector<float>& status_trail_shield_ = hud_.trail_shield;
    std::vector<float>& status_rate_life_ = hud_.rate_life;
    std::vector<float>& status_rate_shield_ = hud_.rate_shield;
    int& status_trail_tick_ = hud_.trail_tick;
    bool framed_ = false;
    float accum_ms_ = 0;

    MeleeModels*& models_ = ctx_.models;
    casc::Storage*& ui_store_ = ctx_.store;
    GroundZ ground_height_{this};
    PickVolumesOf pick_volumes_{this};
    MatchSound sound_;
    std::shared_ptr<ScriptAudio> script_audio_;
    void ensure_audio();
    IconAtlas& icons_ = hud_.icons;
    std::set<std::string> warmed_types_;
    bool warming_ = false;
    bool selection_warm_ = true;
    float& portrait_hz_ = hud_.portrait_hz;
    LivePortraits live_portraits_;
    bool& portrait_async_ = hud_.portrait_async;
    bool mem_step_marked_ = false;
    bool warm_foreign_ = false;
    bool warm_started_ = false;
    std::vector<std::uint8_t> warm_seen_;
    struct PendingWarm {
        std::uint32_t id = 0;
        std::string type;
    };
    std::vector<PendingWarm> warm_pending_;
    std::uint32_t& last_portrait_w_ = hud_.last_portrait_w;
    std::uint32_t& last_portrait_h_ = hud_.last_portrait_h;
    std::vector<std::uint8_t> portrait_call(const std::string& pid, int mode);
    bool card_cache_on_ = false;
    struct CardCache {
        bool valid = false;
        std::uint64_t hash = 0;
        std::vector<std::uint32_t> selection;
        int page = 0;
        std::uint32_t producer = 0;
        std::size_t units = 0;
        std::size_t active = 0, groups = 0;
        CommandCard card;
        std::vector<BuildCardEntry> builds;
        std::vector<AbilityCardEntry> abils;
        std::vector<TrainCardEntry> trains;
        std::vector<SubmenuCardEntry> submenus;
    };
    CardCache card_cache_;
    std::size_t card_cache_hits_ = 0;
    CommandCard compose_command_card_cached(std::vector<BuildCardEntry>& builds, std::vector<AbilityCardEntry>& abils,
                                            std::vector<TrainCardEntry>& trains, std::vector<SubmenuCardEntry>& submenus);
    HudCatalogCache& hud_catalog_ = hud_.catalog;
    void clear_model_caches() {
        hud_.clear_model_caches();
        scene_.clear_model_caches();
    }
    const render::OverlayFont* style_face(const std::string& font_path) { return hud_.style_face(ctx_, font_path); }
    ConsoleTexture& console_tex_ = hud_.console_tex;
    PortraitRenderer& portrait_renderer_ = hud_.portrait_renderer;
    const HudAuthoredRects*& hud_authored_ = hud_.authored;
    void ensure_console_texture(std::uint32_t view_w = 0, std::uint32_t view_h = 0);

    ConsolePanel console_view() const { return hud_.console_view(human_race()); }
    void refresh_hud_layout(std::uint32_t view_w, std::uint32_t view_h) { hud_.refresh_layout(ctx_, view_w, view_h); }
    ControlGroups groups_;
    MessageLog messages_;
    MatchLog match_log_;
    MatchLogWindow message_log_window_;
    sim::ScoreKeeper score_;
    const formats::Model* splat_quad_for(const sim::Unit& u) { return scene_.splat_quad_for(ctx_, camera_, u); }
    float display_height(const std::string& id, bool flying_variant) {
        return scene_.display_height(ctx_, id, flying_variant);
    }
    void spawn_effect_doodads(const std::string& abil_id, sim::Fixed px, sim::Fixed py, int player);
    std::vector<double>& flash_ms_ = hud_.flash_ms;
    double kDoubleClickMs = 500.0;

public:
    void set_double_click_ms(double ms) { if (ms > 0.0) kDoubleClickMs = ms; }

private:
    double& clock_ms_ = ctx_.clock_ms;
    std::vector<std::string> player_names_;
    std::vector<int> last_chat_line_rows_;
    bool last_chat_bar_drawn_ = false;
    std::unique_ptr<RetailGlue> help_glue_;
    int last_help_painted_ = 0;
    int last_social_painted_ = 0;
    int last_chat_panel_painted_ = 0;
    int help_close_px_[4] = {0, 0, 0, 0}, social_close_px_[4] = {0, 0, 0, 0};
    int last_recall_slot_ = -1;
    double last_recall_ms_ = -1e9;
    MatchResult::Outcome outcome_ = MatchResult::Outcome::Ongoing;
    int surrendered_player_ = -1;
    int stalemate_ticks_ = 0;
    bool consume_modal_target(sim::Fixed wx, sim::Fixed wy, bool queued = false);
    bool order_unit(std::uint32_t id, const sim::Order& o, bool queued = false);
    bool stop_unit(std::uint32_t id);
    bool rally_unit(std::uint32_t id, sim::Fixed x, sim::Fixed y, bool queued, int row = 0), rally_selection(sim::Fixed x, sim::Fixed y, bool queued);
    bool train_unit(std::uint32_t producer, const sim::Unit& proto, int minerals, int gas, sim::Fixed time,
                    int pending_cap, int count);
    bool worker_build(std::uint32_t worker, sim::Fixed x, sim::Fixed y, const sim::Unit& proto, int minerals, int gas,
                      sim::Fixed time, sim::Fixed arrive, sim::BuildVerb verb);
    bool card_smart_click(const std::string& tag, const Control& ctrl, const ScreenPoint& p, bool queued);
    bool human_load_all(const std::string& abil_id);
    int load_all_into(std::uint32_t tid, double radius, std::int32_t player, bool trigger = false, bool queued = false) {
        return OrderRules::load_all_into(ctx_, tid, radius, player, trigger, queued);
    }
    bool modal_armed() const { return armed_.any(); }
    void clear_armed_modals() { armed_.clear(); } void rest_commands(); const render::InputState& drop_held_keys(const render::InputState& in, bool locked, render::InputState& out);
    bool minimap_place_armed(sim::Fixed wx, sim::Fixed wy, bool queued);
    std::uint32_t builder_for(sim::Fixed wx, sim::Fixed wy) const;
    void place_pending_build(sim::Fixed wx, sim::Fixed wy, bool have, bool shift);
    bool root_site(const std::string& abil, std::uint32_t id, sim::Fixed& x, sim::Fixed& y) const {
        return OrderRules::root_site(ctx_, camera_, cfg_.human_player, abil, id, x, y);
    }
    bool root_order(sim::Fixed wx, sim::Fixed wy, bool queued = false);
    void step_root_walks();
    CommandCard compose_subgroup_card(std::vector<BuildCardEntry>& builds, std::vector<AbilityCardEntry>& abils,
                                      std::vector<TrainCardEntry>& trains, std::vector<SubmenuCardEntry>& submenus);
    int rules_depth_ = 0;
    std::uint32_t lead_override_ = sim::kNoTarget;
    bool acting_ = false;
    bool remote_act_ = false;
    bool remote_cue_blocked() const;
    int action_count_ = -1;
    bool dispatch_action(const ClientAction& a);
    bool addon_now(std::uint32_t worker, const std::string& structure_unit_id);
    bool gather_node(const ClientAction& a);
    bool land_unit(std::uint32_t id, sim::Fixed x, sim::Fixed y);
    bool geyser_build(std::uint32_t worker, std::uint32_t geyser);
    bool start_root_walk(std::uint32_t id, const std::string& abil, sim::Fixed x, sim::Fixed y);
    bool set_autocast_units(const std::vector<std::uint32_t>& units, const std::string& abil, bool each);
    struct ScriptActor;
    bool script_carries(const sim::Unit& u, const std::string& abil) const;
    bool script_order_ruled_out(std::uint32_t id, const std::string& abil, const std::string& tag, int cmd) const;
    std::optional<bool> script_class_order(std::uint32_t id, const std::string& abil, const std::string& tag, int cmd, std::uint32_t target,
                                           bool has_point, sim::Fixed px, sim::Fixed py, bool queued);
    bool script_walk_order(std::uint32_t id, bool attack, int cmd, std::uint32_t target, bool has_point, sim::Fixed px, sim::Fixed py, bool queued);
    bool script_merge_order(std::uint32_t id, const std::string& abil, std::uint32_t target);
    std::optional<bool> script_place_order(std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target, bool has_point, sim::Fixed px,
                                           sim::Fixed py, bool queued);
    bool script_morph_order(std::uint32_t id, const std::string& abil, bool queued);
    std::optional<bool> script_root_order(const ScriptOrders::ScriptCommand& order);
    void step_defender_approach();
    void wire_cast_folds();
    bool siege_defender_now(std::uint32_t caster, sim::Fixed cx, sim::Fixed cy);
    bool group_cast_cell_ = false;
    bool best_unit_target_pick_ = false;
    bool every_unit_target_cast_ = false;
    std::shared_ptr<OrderCueState> cues_;
    OrderCueState& cues();
    void cue_confirm_point(float x, float y, bool attack);
    void cue_confirm_target(std::uint32_t target);
    void cue_after_order(bool have_point, float x, float y, std::uint32_t target);
    void cue_cursor_point(bool have_point, float x, float y);
    void cue_build_issued(std::uint32_t worker, sim::Fixed x, sim::Fixed y, const std::string& unit_id);
    void cue_ability_placeholder(std::uint32_t caster, const std::string& abil_id, sim::Fixed x, sim::Fixed y);
    void emit_order_cues(std::vector<render::SceneInstance>& scene);
    void draw_order_paths(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const Control& ctrl,
                          const ConsolePanel* clip);
    HudPass hud_pass(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, render::FrameProfLap& lap);
    Control overlay_control(const HudPass& pass) const;
    void overlay_counts(HudPass& pass);
    void overlay_map(HudPass& pass, const std::vector<std::uint32_t>& ordered);
    bool overlay_hover_hidden(std::uint32_t hov) const;
    void overlay_hover(HudPass& pass, std::vector<std::uint32_t>& shown);
    void overlay_world(HudPass& pass);
    void overlay_panes(HudPass& pass, const std::vector<HudView::HarvestSpot>& spots);
    HudCardMark card_mark(int slot, const CommandButton& btn, const std::vector<AbilityCardEntry>& abils);
    void overlay_card(HudPass& pass);
    void pause_menu_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    bool menu_stops_clock() const;
    void overlay_menus(HudPass& pass);
    bool prev_num_[10] = {}, held_num_[10] = {};

    bool pause_menu_open_ = false;
    bool shell_covers_menu_ = false, shell_covers_replay_banner_ = false;
    bool pause_held_ = false;
    EndGamePage end_game_;
    std::function<void()> on_save_, on_load_, on_settings_, on_achievements_;
    bool prev_esc_ = false;
    const std::vector<std::uint32_t>* card_full_selection_ = nullptr;

};

}

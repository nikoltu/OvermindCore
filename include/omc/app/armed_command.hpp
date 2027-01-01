#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/app/selection.hpp"
#include "omc/sim/world.hpp"

namespace omc::formats {
struct Model;
}

namespace omc::app {

struct CameraRig;
struct MatchContext;

bool build_site_old();

struct ArmedCommand {
    struct PlacementGhost {
        bool active = false;
        std::string unit_id;
        float x = 0.0f, y = 0.0f;
        bool ok = false;
        std::vector<std::pair<int, int>> cells;
        std::vector<char> cell_ok;
    };
    struct WarpGhost {
        bool active = false;
        std::string unit_id;
        float x = 0.0f, y = 0.0f;
        bool ok = false;
    };

    bool attack = false;
    bool patrol = false;
    bool move = false;
    bool modal_shift_kept = false;

    std::string cast_abil, cast_cmd;
    AbilTargetMode cast_mode = AbilTargetMode::Unit;
    bool cast_queued = false;
    bool cast_shift_kept = false;

    bool build = false;
    bool refinery = false;
    std::uint32_t build_caster = sim::kNoTarget;
    bool build_transfers_selection = false;
    sim::Unit proto;
    int cost = 0;
    int gas_cost = 0;
    sim::Fixed time;
    bool site_ok = false;
    sim::Fixed site_x, site_y;
    PlacementGhost ghost;

    bool warp = false;
    std::uint32_t warp_gate = sim::kNoTarget;
    std::string warp_unit;
    WarpGhost warp_ghost;
    std::map<std::string, const formats::Model*> warp_build_model;

    bool root = false;
    std::string root_abil;
    bool defender = false;
    std::uint32_t liberator = sim::kNoTarget;
    bool land = false;
    std::uint32_t land_unit = sim::kNoTarget;
    std::string land_addon;
    bool unload = false;
    std::uint32_t unload_unit = sim::kNoTarget;

    int card_page = 0;
    bool esc_card = false;
    float formation_diameter[2] = {6.0f, 8.0f};
    SelectionGroups groups;
    std::vector<std::uint32_t> group_members;

    bool any() const;
    bool moving() const { return attack || patrol || move; }
    bool casting() const { return !cast_abil.empty(); }
    void cancel_cast() {
        cast_abil.clear();
        cast_cmd.clear();
    }
    void clear();
    void clear_moves() { attack = patrol = move = false; }
    void clear_warp();
    void clear_land();
    void clear_unload();
    void clear_defender();
    void clear_root();

    void set_ghost(const MatchContext& ctx, const CameraRig& camera, const std::string& unit_id, sim::Fixed x,
                   sim::Fixed y, bool rules_ok, bool append);
    const formats::Model* ghost_model(const MatchContext& ctx) const;
    const formats::Model* warp_model(const MatchContext& ctx) const;
    bool draws_warp_in(const MatchContext& ctx, const std::string& catalog_id, const formats::Model* drawn);

    void snap_site(const MatchContext& ctx, sim::Fixed& wx, sim::Fixed& wy) const;
    bool on_grid(const MatchContext& ctx, sim::Fixed wx, sim::Fixed wy) const;
    bool site_clear(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy, bool grid) const;
    bool site_fits(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy, bool grid,
                   std::uint32_t builder, sim::CmdError& why) const;
    void show_site(const MatchContext& ctx, const CameraRig& camera, sim::Fixed wx, sim::Fixed wy, bool funds, bool fits,
                   sim::CmdError why);
    static bool on_live_gas(const MatchContext& ctx, sim::Fixed wx, sim::Fixed wy);

    void rebuild_groups(const MatchContext& ctx, const std::vector<std::string>& unit_types);
    std::vector<std::uint32_t> ordered_selection(const MatchContext& ctx) const;
};

}

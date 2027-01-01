#pragma once

#include "omc/rules/repair_ability.hpp"
#include "omc/app/player_options.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/ruleset.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/ui_hotkeys.hpp"
#include "omc/data/environment.hpp"

#include "omc/formats/placed_objects.hpp"
#include "omc/formats/dds.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>

#include "omc/app/build_effects.hpp"
#include "omc/app/caster_composition.hpp"
#include "omc/app/splat_place.hpp"
#include "omc/app/command_bind.hpp"
#include "omc/app/control.hpp"
#include "omc/app/death_filters.hpp"
#include "omc/app/doodad_place.hpp"
#include "omc/app/draw_position.hpp"
#include "omc/app/hud.hpp"
#include "omc/app/hud_blit.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/app/hud_equipment.hpp"
#include "omc/app/hud_hero_ui.hpp"
#include "omc/app/hud_render.hpp"
#include "omc/app/hud_frame.hpp"
#include "omc/app/map_doodads.hpp"
#include "omc/app/melee_commands.hpp"
#include "omc/app/model_cache_key.hpp"
#include "omc/app/net_play.hpp"
#include "omc/app/order_cues.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/casc/storage.hpp"
#include "omc/rules/ability.hpp"
#include "omc/app/morph_plan.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/rules/death_unload.hpp"
#include "omc/rules/restock.hpp"
#include "omc/rules/train_row.hpp"
#include "omc/app/tooltip.hpp"
#include "omc/app/kill_rank.hpp"
#include "omc/app/label_look.hpp"
#include "omc/app/shield_flare.hpp"
#include "omc/app/creep_engulf.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/economy.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/audio/vorbis.hpp"
#include "omc/audio/wasapi.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/render/anim.hpp"
#include "omc/data/audio.hpp"
#include "omc/data/catalog.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/build.hpp"
#include "omc/render/creep_layer.hpp"
#include "omc/app/water_material.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/sim/transport.hpp"
#include "omc/render/prim.hpp"
#include "omc/render/quality.hpp"
#include "omc/ui/font.hpp"


namespace omc::app {

int fog_ground_state(int state, bool type_hidden);

int fog_body_state(int player, int state, bool type_hidden);

std::array<float, 3> unit_draw_scale(const data::Catalog* cat, const std::string& id);

using sim::Unit;

std::uint64_t doodad_seed(const formats::PlacedDoodad& d);

float model_blend_ms(const data::Catalog& cat, const std::string& model_id);

static const float kCombatCueTrim = 0.85f;

static const float kUiCueTrim = 0.90f;

int race_index(const data::Catalog* cat, const std::string& catalog_id, const std::string& token);

const std::array<IconAtlas::Icon, 9>& border_pieces(const std::string& key, const IconAtlas::Icon& src);

struct AllianceTint {
    bool on = false;
    bool blind = false;
    const data::Catalog* cat = nullptr;
    std::vector<std::uint8_t> rel;
    data::Catalog::OverrideColor colour[4];
};

extern AllianceTint g_alliance_tint;

enum class SideColour { Self, Ally, Hostile, Neutral };
data::Catalog::OverrideColor blind_colour(SideColour side);
std::array<int, 3> grid_colour(bool ok);

std::array<float, 4> team_colour_for(const data::Catalog* cat, int player, bool selected);

std::array<float, 4> team_emissive_for(const data::Catalog* cat, int player);

std::array<std::uint8_t, 3> minimap_attacked_rgb(const data::Catalog* cat, int player);

void keep_pointer_only(const render::InputState& in, render::InputState& locked);
void keep_menu_key(const data::Catalog* cat, const render::InputState& in, render::InputState& locked);
void keep_bar_clicks(const HudMenuUi& windows, const HudButtons& buttons, const render::InputState& in, render::InputState& locked);
bool geyser_covered(const sim::World& world, const sim::Unit& u);

bool card_route_old();

bool card_hotkey_first_char_old();

int card_slot_for_keys(const CommandCard& card, const std::vector<std::string>& keys);

int card_slot_for_key(const CommandCard& card, char key);

static constexpr std::int32_t kNeutralMorphCaster = -2;


bool keep_layer_anims(formats::Model& mesh, const formats::Model& model, int seq);

bool runs_by_itself(const data::Catalog& cat, const sim::Unit& u, const std::string& unit_type, const std::string& ability);

}

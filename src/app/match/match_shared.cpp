#include "match_internal.hpp"

namespace omc::app {

int fog_ground_state(int state, bool type_hidden) {
    static const bool black = std::getenv("OMC_FOG_BLACK_MASK") != nullptr;
    return !black && !type_hidden && state == int(sim::Visibility::Hidden) ? int(sim::Visibility::Explored) : state;
}
int fog_body_state(int player, int state, bool type_hidden) {
    static const bool explored = std::getenv("OMC_FOG_EXPLORED") != nullptr;
    if (player < 0) return fog_ground_state(state, type_hidden);
    return explored && state == int(sim::Visibility::Hidden) ? int(sim::Visibility::Explored) : state;
}

std::array<float, 3> unit_draw_scale(const data::Catalog* cat, const std::string& id) {
    if (!cat) return {1.0f, 1.0f, 1.0f};
    static const bool off = std::getenv("OMC_NO_MODEL_SCALE") != nullptr;
    static std::uint64_t cached_for = 0;
    static std::unordered_map<std::string, std::array<float, 3>> cache;
    if (cached_for != cat->data_stamp()) { cache.clear(); cached_for = cat->data_stamp(); }
    const auto it = cache.find(id);
    if (it != cache.end()) return it->second;
    std::array<float, 3> s = cat->unit_render_scale(data::unit_actor_id(*cat, id));
    if (!off) {
        const std::array<float, 3> m = data::resolve_unit_model_scale(*cat, id);
        for (std::size_t i = 0; i < 3; ++i) s[i] *= m[i];
    }
    cache.emplace(id, s);
    return s;
}

std::uint64_t doodad_seed(const formats::PlacedDoodad& d) {
    std::uint64_t dseed = 1469598103934665603ull;
    for (char ch : d.type) dseed = (dseed ^ std::uint64_t(std::uint8_t(ch))) * 1099511628211ull;
    for (float f : {d.x, d.y}) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        dseed = (dseed ^ std::uint64_t(bits)) * 1099511628211ull;
    }
    return dseed;
}

namespace {

std::array<float, 4> team_colour(int player, bool selected) {
    std::array<float, 4> c;
    if (player == 0)
        c = {0.85f, 0.15f, 0.12f, 1.0f};
    else if (player == 1)
        c = {0.15f, 0.35f, 0.90f, 1.0f};
    else
        return {0, 0, 0, -1.0f};
    if (selected)
        for (int i = 0; i < 3; ++i) c[i] = std::min(1.0f, c[i] + 0.35f);
    return c;
}

int race_of(const std::string& t) {
    static const char* kProtoss[] = {"Probe", "Zealot", "Stalker", "Sentry", "Adept",
        "Immortal", "Colossus", "Nexus", "Pylon", "Gateway", "WarpGate", "Assimilator",
        "Cybernetics", "Forge", "Stargate", "Robotics", "Twilight", "Dark", "Templar",
        "Archon", "Phoenix", "Oracle", "Void", "Carrier", "Tempest", "Mothership",
        "Observer", "WarpPrism", "Disruptor"};
    static const char* kZerg[] = {"Drone", "Zergling", "Baneling", "Roach", "Ravager",
        "Hydralisk", "Lurker", "Infestor", "SwarmHost", "Ultralisk", "Overlord", "Overseer",
        "Mutalisk", "Corruptor", "Brood", "Viper", "Queen", "Hatchery", "Lair", "Hive",
        "Spawning", "Extractor", "Spire", "Nydus", "Creep", "Roach", "Baneling"};
    for (const char* s : kProtoss) if (t.find(s) != std::string::npos) return 1;
    for (const char* s : kZerg) if (t.find(s) != std::string::npos) return 2;
    return 0;
}

}

int race_index(const data::Catalog* cat, const std::string& catalog_id, const std::string& token) {
    if (cat && !catalog_id.empty())
        if (const int r = cat->unit_race_index(catalog_id); r >= 0) return r;
    return race_of(token);
}

const std::array<IconAtlas::Icon, 9>& border_pieces(const std::string& key, const IconAtlas::Icon& src) {
    static std::map<std::string, std::array<IconAtlas::Icon, 9>> cache;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    std::array<IconAtlas::Icon, 9> pc;
    const std::uint32_t s = src.w / 4, w = src.w;
    auto cut = [&](IconAtlas::Icon& ic, std::uint32_t sx, std::uint32_t sy, std::uint32_t cw, std::uint32_t ch, bool transpose) {
        if (s == 0 || sy + ch > src.h || sx + cw > src.w) return;
        ic.w = transpose ? ch : cw;
        ic.h = transpose ? cw : ch;
        ic.rgba.assign(std::size_t(cw) * ch * 4, 0);
        for (std::uint32_t y = 0; y < ch; ++y)
            for (std::uint32_t x = 0; x < cw; ++x) {
                const std::size_t si = (std::size_t(sy + y) * src.w + sx + x) * 4;
                const std::size_t di = transpose ? (std::size_t(x) * ic.w + y) * 4 : (std::size_t(y) * ic.w + x) * 4;
                std::copy_n(&src.rgba[si], 4, &ic.rgba[di]);
            }
    };
    for (std::uint32_t i = 0; i < 4; ++i) cut(pc[i], i * s, 0, s, s, false);
    cut(pc[4], 0, s, w, s, true);
    cut(pc[5], 0, 2 * s, w, s, true);
    cut(pc[6], 0, 3 * s, w, s, false);
    cut(pc[7], 0, 4 * s, w, s, false);
    cut(pc[8], 0, 5 * s, s, s, false);
    return cache.emplace(key, std::move(pc)).first->second;
}

static std::array<std::atomic<int>, 16> g_map_team_slot = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
void set_map_team_slots(const std::array<int, 16>& slots) {
    const bool none = std::getenv("OMC_NO_MAP_TEAM_COLOR") != nullptr;
    for (std::size_t i = 0; i < slots.size(); ++i) g_map_team_slot[i] = none ? -1 : slots[i];
}
std::array<int, 16> map_team_slots() {
    std::array<int, 16> out;
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = g_map_team_slot[i];
    return out;
}
static int team_slot_of(int player) {
    if (player < 0) return 0;
    if (player < 16 && g_map_team_slot[std::size_t(player)] >= 0) return g_map_team_slot[std::size_t(player)];
    return player + 1;
}

AllianceTint g_alliance_tint;

data::Catalog::OverrideColor blind_colour(SideColour side) {
    static constexpr float kRgb[4][3] = {{20, 70, 240}, {20, 150, 240}, {255, 140, 20}, {120, 180, 240}};
    data::Catalog::OverrideColor c;
    for (std::size_t k = 0; k < 3; ++k) c.diffuse[k] = c.selected[k] = kRgb[std::size_t(side)][k] / 255.0f;
    c.set = true;
    return c;
}

std::array<int, 3> grid_colour(bool ok) {
    if (player_options().color_blind) return ok ? std::array<int, 3>{20, 150, 240} : std::array<int, 3>{255, 140, 20};
    return {ok ? 60 : 225, ok ? 215 : 60, 60};
}

static const data::Catalog::OverrideColor* alliance_override(const data::Catalog* cat, int player) {
    const AllianceTint& t = g_alliance_tint;
    if (!t.on || !cat || cat != t.cat) return nullptr;
    const int k = player < 0 || std::size_t(player) >= t.rel.size() ? 3 : int(t.rel[std::size_t(player)]);
    return t.colour[k].set ? &t.colour[k] : nullptr;
}

const std::array<IconAtlas::Icon, 9>& hud_border_pieces(const std::string& key, const IconAtlas::Icon& src) {
    return border_pieces(key, src);
}

std::array<float, 4> team_colour_for(const data::Catalog* cat, int player, bool selected) {
    if (const data::Catalog::OverrideColor* oc = alliance_override(cat, player)) {
        const std::array<float, 3>& c = selected ? oc->selected : oc->diffuse;
        return {c[0], c[1], c[2], 1.0f};
    }
    static const bool neutral_slot = std::getenv("OMC_NO_NEUTRAL_TEAM") == nullptr;
    if (player < 0 && !(cat && neutral_slot)) return {0, 0, 0, -1.0f};
    if (player < 0) selected = false;
    if (cat) {
        static std::uint64_t cached_for = 0;
        static std::vector<data::TeamColor> palette;
        if (cached_for != cat->data_stamp()) {
            palette = data::team_colors(*cat);
            cached_for = cat->data_stamp();
        }
        for (const data::TeamColor& tc : palette)
            if (tc.slot == team_slot_of(player)) {
                if (selected) return {tc.selected[0], tc.selected[1], tc.selected[2], 1.0f};
                return {tc.diffuse[0], tc.diffuse[1], tc.diffuse[2], 1.0f};
            }
    }
    return team_colour(player, selected);
}

std::array<float, 4> team_emissive_for(const data::Catalog* cat, int player) {
    static const bool kNoTeamEmissive = std::getenv("OMC_NO_TEAM_EMISSIVE") != nullptr;
    if (!cat || kNoTeamEmissive) return {0, 0, 0, -1.0f};
    if (const data::Catalog::OverrideColor* oc = alliance_override(cat, player)) return {oc->emissive[0], oc->emissive[1], oc->emissive[2], 1.0f};
    static std::uint64_t cached_for = 0;
    static std::vector<data::TeamColor> palette;
    if (cached_for != cat->data_stamp()) {
        palette = data::team_colors(*cat);
        cached_for = cat->data_stamp();
    }
    const int slot = team_slot_of(player);
    for (const data::TeamColor& tc : palette)
        if (tc.slot == slot && tc.emissive[3] >= 0.0f) return {tc.emissive[0], tc.emissive[1], tc.emissive[2], 1.0f};
    return {0, 0, 0, -1.0f};
}

std::array<std::uint8_t, 3> minimap_attacked_rgb(const data::Catalog* cat, int player) {
    std::array<std::uint8_t, 3> out = {255, 0, 0};
    if (!cat) return out;
    static std::uint64_t cached_for = 0;
    static std::vector<data::TeamColor> palette;
    if (cached_for != cat->data_stamp()) {
        palette = data::team_colors(*cat);
        cached_for = cat->data_stamp();
    }
    static const bool kOldSlot = std::getenv("OMC_MINIMAP_FLASH_SLOT_OLD") != nullptr;
    const int slot = kOldSlot ? player + 1 : team_slot_of(player);
    for (const data::TeamColor& tc : palette)
        if (tc.slot == slot) {
            for (int k = 0; k < 3; ++k) out[std::size_t(k)] = std::uint8_t(tc.attacked[k] * 255.0f + 0.5f);
            break;
        }
    return out;
}

bool card_route_old() {
    static const bool v = std::getenv("OMC_CARD_ROUTE_OLD") != nullptr;
    return v;
}

bool keep_layer_anims(formats::Model& mesh, const formats::Model& model, int seq) {
    if (seq < 0 || std::size_t(seq) >= model.stg.size() || std::size_t(seq) >= model.sequences.size()) return false;
    std::vector<std::uint32_t> ids;
    for (const formats::M3Material& mt : mesh.materials)
        for (const formats::M3Layer& ly : mt.layers) {
            const formats::M3Layer::AnimRefs& a = ly.anim;
            const std::uint32_t refs[7][2] = {{a.bright_mult_flags, a.bright_mult_id}, {a.midtone_flags, a.midtone_id},   {a.uv_offset_flags, a.uv_offset_id},
                                              {a.uv_angle_flags, a.uv_angle_id},       {a.uv_tiling_flags, a.uv_tiling_id}, {a.brightness_flags, a.brightness_id},
                                              {a.flipbook_frame_flags, a.flipbook_frame_id}};
            for (const auto& r : refs)
                if (r[0] != 0) ids.push_back(r[1]);
        }
    formats::M3STC keep;
    for (std::uint32_t si : model.stg[std::size_t(seq)].stc_indices) {
        if (si >= model.stc.size()) continue;
        const formats::M3STC& sc = model.stc[si];
        for (std::size_t k = 0; k < sc.anim_ids.size() && k < sc.anim_refs.size(); ++k) {
            const std::uint32_t id = sc.anim_ids[k];
            if (std::find(ids.begin(), ids.end(), id) == ids.end() || std::find(keep.anim_ids.begin(), keep.anim_ids.end(), id) != keep.anim_ids.end()) continue;
            const std::uint32_t slot = sc.anim_refs[k] >> 16, elem = sc.anim_refs[k] & 0xFFFFu;
            if (slot >= 13 || elem >= sc.sd[slot].size()) continue;
            keep.sd[slot].push_back(sc.sd[slot][elem]);
            keep.anim_ids.push_back(id);
            keep.anim_refs.push_back((slot << 16) | std::uint32_t(keep.sd[slot].size() - 1));
        }
    }
    if (keep.anim_ids.empty()) return false;
    mesh.stc.assign(1, std::move(keep));
    mesh.stg.assign(1, formats::M3STG{});
    mesh.stg[0].stc_indices = {0};
    mesh.sequences.assign(1, model.sequences[std::size_t(seq)]);
    return true;
}

}

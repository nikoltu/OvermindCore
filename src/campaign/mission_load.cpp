#include "omc/campaign/mission_load.hpp"

#include <cctype>
#include <cstdlib>
#include <exception>
#include <map>
#include <stdexcept>
#include <utility>

#include "omc/casc/mndx.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"
#include "omc/formats/map_info.hpp"
#include "omc/formats/placed_objects.hpp"
#include "omc/formats/terrain.hpp"
#include "omc/formats/terrain_grid.hpp"

namespace omc::campaign {

std::vector<std::string> liberty_campaign_roots() {
    return {
        "campaigns/liberty.sc2campaign/base.sc2data",
        "campaigns/libertystory.sc2campaign/base.sc2data",
    };
}

static std::string trim_slash(std::string p) {
    if (!p.empty() && p.back() == '/') p.pop_back();
    return p;
}

std::string mission_local_data_root(const std::string& map_prefix) {
    if (map_prefix.empty()) return {};
    return trim_slash(map_prefix) + "/base.sc2data";
}

namespace {

std::string lower_slash(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct StoreFolder {
    const casc::Storage& store;
    std::string base;
    mutable std::map<std::string, std::vector<std::uint8_t>> cache;
    mutable std::map<std::string, bool> present;

    bool contains(const std::string& name) const {
        auto it = present.find(name);
        if (it != present.end()) return it->second;
        bool ok = true;
        try {
            cache[name] = store.read_by_name(base + name);
        } catch (const std::exception&) {
            ok = false;
        }
        present[name] = ok;
        return ok;
    }
    std::vector<std::uint8_t> read_file(const std::string& name) const {
        if (!contains(name)) throw std::runtime_error("mission folder: no " + name);
        return cache[name];
    }
    std::vector<std::string> list() const {
        std::vector<std::string> out;
        if (!store.has_mndx()) return out;
        const std::string lb = lower_slash(base);
        for (const auto& entry : store.mndx().enumerate()) {
            const std::string& p = entry.first;
            if (p.size() <= lb.size() || lower_slash(p.substr(0, lb.size())) != lb) continue;
            out.push_back(p.substr(lb.size()));
        }
        return out;
    }
};

bool story_map_old() {
    const char* e = std::getenv("OMC_STORY_MAP_OLD");
    return e && *e && *e != '0';
}

formats::LoadedMap load_flat_map(const formats::MapInfoHeader& info) {
    formats::LoadedMap out;
    out.info = info;
    out.width = out.terrain.width = info.width;
    out.height = out.terrain.height = info.height;
    const std::size_t cells = out.terrain.cell_count();
    out.terrain.heights.assign(cells, 0.0f);
    out.terrain.blocked.assign(cells, 0);
    out.terrain.flags.assign(cells, 0);
    out.nav.configure(int(info.width), int(info.height), sim::Fixed::from_int(1), sim::Fixed(), sim::Fixed());
    return out;
}

}

formats::LoadedMap load_mission_map_full(const casc::Storage& store, const std::string& map_prefix) {
    const StoreFolder folder{store, trim_slash(map_prefix) + "/", {}, {}};
    if (!folder.contains("t3HeightMap") && folder.contains("MapInfo") && !story_map_old()) {
        const formats::MapInfoHeader info = formats::parse_map_info(folder.read_file("MapInfo"));
        if (info.width && info.height && info.width <= 1024 && info.height <= 1024) {
            formats::LoadedMap flat = load_flat_map(info);
            formats::load_map_content(folder, flat);
            return flat;
        }
    }
    return formats::load_map_terrain_from(folder);
}

std::vector<std::uint8_t> load_mission_trigger_chunk(const casc::Storage& store,
                                                     const std::string& map_prefix) {
    return store.read_by_name(trim_slash(map_prefix) + "/Triggers");
}

formats::LoadedMap load_mission_map(const casc::Storage& store, const std::string& map_prefix) {
    const std::string base = trim_slash(map_prefix) + "/";

    auto read_chunk = [&](const char* name, bool& ok) -> std::vector<std::uint8_t> {
        try {
            ok = true;
            return store.read_by_name(base + name);
        } catch (const std::exception&) {
            ok = false;
            return {};
        }
    };

    bool ok = false;
    std::vector<std::uint8_t> hb = read_chunk("t3HeightMap", ok);
    if (!ok) {
        bool have = false;
        const std::vector<std::uint8_t> mi = read_chunk("MapInfo", have);
        if (have && !story_map_old()) {
            const formats::MapInfoHeader info = formats::parse_map_info(mi);
            if (info.width && info.height && info.width <= 1024 && info.height <= 1024) {
                formats::LoadedMap flat = load_flat_map(info);
                const std::vector<std::uint8_t> objs = read_chunk("Objects", have);
                if (have) flat.objects = formats::parse_placed_objects(objs);
                return flat;
            }
        }
        throw std::runtime_error("mission_load: no t3HeightMap under '" + base + "' (not a terrain map?)");
    }

    formats::LoadedMap out;
    out.heightmap = formats::HeightMap::parse(hb);

    formats::TerrainQuantize q;
    std::vector<std::uint8_t> tx = read_chunk("t3Terrain.xml", ok);
    if (ok) {
        const core::XmlNode root = core::xml_parse(std::string(tx.begin(), tx.end()));
        q = formats::parse_terrain_quantize(root);
        out.tileset = formats::parse_terrain_tileset(root);
        out.tileset_textures = formats::parse_terrain_textures(root);
    }

    out.terrain = formats::build_terrain_grid(out.heightmap, hb, q);
    out.quantize = q;
    out.heightmap_raw = hb;
    out.width = out.terrain.width;
    out.height = out.terrain.height;
    out.blocked_cells = formats::terrain_grid_to_nav(out.terrain, out.nav);

    std::vector<std::uint8_t> clif = read_chunk("t3SyncCliffLevel", ok);
    if (ok) {
        try {
            out.cliff = formats::CliffMap::parse(clif);
            if (!out.cliff.empty()) {
                const int nw = out.nav.width(), nh = out.nav.height();
                const int cw = int(out.cliff.width), ch = int(out.cliff.height);
                const int mw = cw < nw ? cw : nw, mh = ch < nh ? ch : nh;
                for (int y = 0; y < mh; ++y)
                    for (int x = 0; x < mw; ++x)
                        out.nav.set_level(x, y, out.cliff.levels[std::size_t(y) * cw + x]);
                out.nav.mark_ramps_from_levels();
                out.has_cliff_levels = out.nav.has_levels();
            }
        } catch (const std::exception&) {
            out.cliff = formats::CliffMap{};
            out.has_cliff_levels = false;
        }
    }

    std::vector<std::uint8_t> wtr = read_chunk("t3Water", ok);
    if (ok) {
        try {
            formats::WaterMap wm = formats::WaterMap::parse(wtr);
            if (!wm.empty()) out.water = std::move(wm);
        } catch (const std::exception&) {
            out.water = formats::WaterMap{};
        }
    }

    std::vector<std::uint8_t> objs = read_chunk("Objects", ok);
    if (ok) out.objects = formats::parse_placed_objects(objs);

    std::vector<std::uint8_t> mi = read_chunk("MapInfo", ok);
    if (ok) out.info = formats::parse_map_info(mi);

    std::vector<std::uint8_t> ti = read_chunk("t3SyncTextureInfo", ok);
    bool have_ti = ok;
    std::vector<std::uint8_t> tm = read_chunk("t3TextureMasks", ok);
    bool have_tm = ok;
    if (have_ti && have_tm) {
        try {
            out.texture_info = formats::TextureInfo::parse(ti);
            out.texture_mask = formats::TextureMask::parse(tm);
            out.has_splat = out.texture_mask.mask_w == out.texture_info.width * 8 &&
                            out.texture_mask.mask_h == out.texture_info.height * 8;
        } catch (const std::exception&) {
            out.texture_info = formats::TextureInfo{};
            out.texture_mask = formats::TextureMask{};
            out.has_splat = false;
        }
    }

    return out;
}

}

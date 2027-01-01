#include "omc/app/front_end/map_setup.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

void MapSetup::set_list(std::vector<platform::MapEntry> list, const char* arena_label, const std::string& stored) {
    maps.assign(1, platform::MapEntry{"", arena_label});
    for (auto& m : list) maps.push_back(std::move(m));
    sel_map = maps.size() > 1 ? 1 : 0;
    thumb_cursor = 0;
    if (!stored.empty())
        for (std::size_t i = 1; i < maps.size(); ++i)
            if (maps[i].path == stored) sel_map = int(i);
    map_scroll = 0;
}

// A map without a stored preview image shows its terrain: open ground in green shaded by height, blocked ground dark.
bool minimap_from_terrain(const formats::LoadedMap& m, std::uint32_t& out_w, std::uint32_t& out_h, std::vector<std::uint8_t>& rgba) {
    static const bool terrain_old = std::getenv("OMC_MINIMAP_TERRAIN_OLD") != nullptr;
    if (terrain_old) return false;
    const formats::TerrainGrid& g = m.terrain;
    if (!g.width || !g.height || g.heights.size() < g.cell_count() || g.blocked.size() < g.cell_count()) return false;
    float lo = 1e30f, hi = -1e30f;
    for (std::size_t i = 0; i < g.cell_count(); ++i)
        if (!g.blocked[i]) {
            lo = std::min(lo, g.heights[i]);
            hi = std::max(hi, g.heights[i]);
        }
    if (lo > hi) lo = hi = 0.0f;
    const float span = std::max(hi - lo, 1.0f);
    out_w = g.width;
    out_h = g.height;
    rgba.assign(std::size_t(out_w) * out_h * 4, 255);
    for (std::uint32_t py = 0; py < out_h; ++py)
        for (std::uint32_t px = 0; px < out_w; ++px) {
            const std::uint32_t y = out_h - 1 - py;
            const std::size_t i = g.idx(px, y);
            float r, gr, b;
            if (g.blocked[i]) {
                r = 30.0f, gr = 40.0f, b = 54.0f;
            } else {
                const float h = std::clamp((g.heights[i] - lo) / span, 0.0f, 1.0f);
                const float east = px + 1 < g.width ? g.heights[g.idx(px + 1, y)] : g.heights[i];
                const float north = y + 1 < g.height ? g.heights[g.idx(px, y + 1)] : g.heights[i];
                const float light = std::clamp(1.0f + (g.heights[i] - east) * 0.35f + (g.heights[i] - north) * 0.35f, 0.6f, 1.4f);
                const float k = (0.55f + 0.45f * h) * light;
                r = 70.0f * k, gr = 118.0f * k, b = 52.0f * k;
            }
            std::uint8_t* o = &rgba[(std::size_t(py) * out_w + px) * 4];
            o[0] = std::uint8_t(std::clamp(r, 0.0f, 255.0f));
            o[1] = std::uint8_t(std::clamp(gr, 0.0f, 255.0f));
            o[2] = std::uint8_t(std::clamp(b, 0.0f, 255.0f));
        }
    return true;
}

IconAtlas::Icon MapSetup::read_minimap(casc::Storage& store, const platform::MapEntry& e) {
    IconAtlas::Icon full;
    try {
        std::vector<std::uint8_t> bytes;
        if (e.casc) bytes = store.read_by_name(e.path);
        else {
            std::ifstream in(omc::platform::u8path(e.path), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        formats::Mpq arc = formats::Mpq::open(std::move(bytes));
        if (arc.contains("Minimap.tga")) {
            formats::TgaInfo ti;
            full.rgba = formats::decode_tga(arc.read_file("Minimap.tga"), ti);
            full.w = ti.width;
            full.h = ti.height;
        }
    } catch (const std::exception&) {
        full = IconAtlas::Icon{};
    }
    return full;
}

IconAtlas::Icon MapSetup::thumb_of(const IconAtlas::Icon& full) {
    IconAtlas::Icon small;
    if (!full.ok()) return small;
    constexpr std::uint32_t kSide = 64;
    small.w = small.h = kSide;
    small.rgba.assign(std::size_t(kSide) * kSide * 4, 0);
    draw::blit_fit(small.rgba, kSide, kSide, 0, 0, int(kSide), int(kSide), full.rgba.data(), full.w, full.h);
    return small;
}

const IconAtlas::Icon* MapSetup::preview(casc::Storage& store, int index) {
    if (index <= 0 || index >= int(maps.size())) return nullptr;
    const platform::MapEntry& e = maps[std::size_t(index)];
    if (e.path.empty()) return nullptr;
    auto it = preview_cache.find(e.path);
    if (it != preview_cache.end()) return it->second.ok() ? &it->second : nullptr;
    if (preview_failed == e.path) return nullptr;
    if (ahead && ahead->on && !window_whole_old()) {
        ahead->ask("preview|" + e.path, [this, e, &store](RetailGlue&) -> MenuAhead::Adopt {
            auto got = std::make_shared<IconAtlas::Icon>();
            try {
                *got = read_preview(store, e);
            } catch (const std::exception&) {
            }
            return [this, path = e.path, got] { preview_cache[path] = std::move(*got); };
        });
        return nullptr;
    }
    IconAtlas::Icon icon;
    try {
        icon = read_preview(store, e);
    } catch (const std::exception&) {
        preview_failed = e.path;
        return nullptr;
    }
    IconAtlas::Icon& slot = preview_cache[e.path];
    slot = std::move(icon);
    return slot.ok() ? &slot : nullptr;
}

IconAtlas::Icon MapSetup::read_preview(casc::Storage& store, const platform::MapEntry& e) {
    IconAtlas::Icon icon;
    std::vector<std::uint8_t> bytes;
    if (e.casc) bytes = store.read_by_name(e.path);
    else {
        std::ifstream in(omc::platform::u8path(e.path), std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    formats::Mpq arc = formats::Mpq::open(std::move(bytes));
    if (arc.contains("Minimap.tga")) {
        formats::TgaInfo ti;
        std::vector<std::uint8_t> px = formats::decode_tga(arc.read_file("Minimap.tga"), ti);
        if (ti.width && ti.height && px.size() == std::size_t(ti.width) * ti.height * 4) {
            icon.w = ti.width;
            icon.h = ti.height;
            icon.rgba = std::move(px);
        }
    }
    if (!icon.ok() && arc.contains("t3HeightMap")) {
        try {
            const formats::LoadedMap lm = formats::load_map_terrain_from(arc);
            minimap_from_terrain(lm, icon.w, icon.h, icon.rgba);
        } catch (const std::exception&) {
        }
    }
    return icon;
}

bool MapSetup::next_thumb() {
    while (thumb_cursor < maps.size() && (maps[thumb_cursor].path.empty() || thumb_cache.count(maps[thumb_cursor].path))) ++thumb_cursor;
    return thumb_cursor < maps.size();
}

void MapSetup::warm_thumbs(casc::Storage& store, int budget) {
    for (; budget > 0 && thumb_cursor < maps.size(); ++thumb_cursor) {
        const platform::MapEntry& e = maps[thumb_cursor];
        if (e.path.empty() || thumb_cache.count(e.path)) continue;
        --budget;
        thumb_cache[e.path] = thumb_of(read_minimap(store, e));
    }
}

const IconAtlas::Icon* MapSetup::thumb(int index) const {
    if (index <= 0 || index >= int(maps.size())) return nullptr;
    const auto it = thumb_cache.find(maps[std::size_t(index)].path);
    return it != thumb_cache.end() && it->second.ok() ? &it->second : nullptr;
}

int MapSetup::start_count(casc::Storage& store, int index) {
    if (index < 0 || index >= int(maps.size())) return 2;
    const platform::MapEntry& e = maps[std::size_t(index)];
    if (e.path.empty()) return 4;
    const int n = authored_starts(store, index);
    return n < 2 ? 2 : std::min(n, 8);
}

int MapSetup::authored_starts(casc::Storage& store, int index) {
    const platform::MapEntry& e = maps[std::size_t(index)];
    auto it = map_starts_cache.find(e.path);
    if (it != map_starts_cache.end()) return it->second;
    const int n = read_starts(store, e);
    map_starts_cache[e.path] = n;
    return n;
}

int MapSetup::read_starts(casc::Storage& store, const platform::MapEntry& e) {
    int n = 0;
    try {
        std::vector<std::uint8_t> bytes;
        if (e.casc) bytes = store.read_by_name(e.path);
        else {
            std::ifstream in(omc::platform::u8path(e.path), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        formats::Mpq arc = formats::Mpq::open(std::move(bytes));
        if (arc.contains("Objects")) n = int(formats::parse_placed_objects(arc.read_file("Objects")).start_locations.size());
    } catch (const std::exception&) {
    }
    return n;
}

int MapSetup::first_real(casc::Storage& store) {
    static const bool any_map = std::getenv("OMC_FIRST_MAP_OLD") != nullptr;
    int first = -1;
    for (std::size_t i = 0; i < maps.size(); ++i) {
        if (maps[i].path.empty()) continue;
        if (first < 0) first = int(i);
        if (any_map) break;
        if (!maps[i].folder && authored_starts(store, int(i)) >= 2) return int(i);
    }
    return first;
}

void MapSetup::ask_first(casc::Storage& store) {
    if (!ahead) return;
    ahead->ask("first map", [this, list = maps, known = map_starts_cache, &store](RetailGlue&) -> MenuAhead::Adopt {
        auto got = std::make_shared<std::map<std::string, int>>();
        for (const platform::MapEntry& e : list) {
            if (e.path.empty() || e.folder) continue;
            const auto it = known.find(e.path);
            const int n = it != known.end() ? it->second : read_starts(store, e);
            if (it == known.end()) got->emplace(e.path, n);
            if (n >= 2) break;
        }
        return [this, got] { map_starts_cache.merge(*got); };
    }, false);
}

const MapSetup::Docs* MapSetup::docs(const platform::MapEntry& e) {
    const auto it = map_docs.find(e.path);
    if (it != map_docs.end()) return &it->second;
    if (ahead && ahead->on && !window_whole_old()) {
        ahead->ask("docs|" + e.path, [this, e](RetailGlue&) -> MenuAhead::Adopt {
            auto got = std::make_shared<Docs>(read_docs(e));
            return [this, path = e.path, got] { map_docs[path] = std::move(*got); };
        });
        return nullptr;
    }
    return &(map_docs[e.path] = read_docs(e));
}

MapSetup::Docs MapSetup::read_docs(const platform::MapEntry& e) {
    Docs out;
    try {
        std::ifstream in(omc::platform::u8path(e.path), std::ios::binary);
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const formats::Mpq arc = formats::Mpq::open(std::move(bytes));
        for (const char* f : {"enUS.SC2Data\\LocalizedData\\GameStrings.txt", "enus.sc2data\\LocalizedData\\GameStrings.txt"}) {
            const std::vector<std::uint8_t> b = arc.read_file(f);
            const std::string text(b.begin(), b.end());
            const std::string head = "DocInfo/";
            for (std::size_t k = text.find(head); k != std::string::npos; k = text.find(head, k + head.size())) {
                const std::size_t a = k + head.size(), z = std::min(text.find_first_of("\r\n", a), text.size());
                const std::size_t is = text.find('=', a);
                if (is < z) out.emplace(text.substr(a, is - a), text.substr(is + 1, z - is - 1));
            }
        }
    } catch (const std::exception&) {
    }
    return out;
}

std::string MapSetup::display_name(int index) {
    if (index < 0 || index >= int(maps.size())) return std::string();
    const platform::MapEntry& e = maps[std::size_t(index)];
    if (e.path.empty() || e.casc) return e.name;
    const Docs* d = docs(e);
    if (!d) return e.name;
    const auto it = d->find("Name");
    return it == d->end() || it->second.empty() ? e.name : it->second;
}

std::string MapSetup::doc_info(int index, const std::string& key) {
    if (index < 0 || index >= int(maps.size())) return std::string();
    const platform::MapEntry& e = maps[std::size_t(index)];
    if (e.path.empty() || e.casc) return std::string();
    const Docs* d = docs(e);
    if (!d) return std::string();
    const auto it = d->find(key);
    return it == d->end() ? std::string() : it->second;
}

int MapSetup::by_title(const std::string& title) const {
    for (std::size_t i = 0; i < maps.size(); ++i)
        if (maps[i].name == title) return int(i);
    return -1;
}

}

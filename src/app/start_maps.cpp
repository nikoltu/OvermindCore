#include "omc/app/start_maps.hpp"

#include <algorithm>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <utility>

#include "omc/app/casc_maps.hpp"
#include "omc/casc/blte.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/formats/mpq.hpp"

namespace omc::app {

float StartProgress::fraction() const {
    const int all = total.load();
    return all > 0 ? std::clamp(float(done.load()) / float(all), 0.0f, 1.0f) : 0.0f;
}

namespace {

std::string map_label(const std::string& path, const std::string& title, const std::string& tileset, std::uint32_t w, std::uint32_t h) {
    const std::string size = std::to_string(w) + "x" + std::to_string(h);
    return !title.empty() ? title + " (" + size + ")" : (tileset.empty() ? detail::map_stem(path).substr(0, 8) : tileset) + " " + size;
}

std::uint32_t word_at(const std::vector<std::uint8_t>& b, std::size_t at) {
    return std::uint32_t(b[at]) | std::uint32_t(b[at + 1]) << 8 | std::uint32_t(b[at + 2]) << 16 | std::uint32_t(b[at + 3]) << 24;
}

}

std::string name_map_bytes(const std::string& path, std::vector<std::uint8_t> bytes) {
    if (std::getenv("OMC_START_MAP_NAMES_OLD")) {
        const std::string title = read_casc_map_name(bytes);
        const formats::LoadedMap lm = formats::load_map_terrain(std::move(bytes));
        return map_label(path, title, lm.tileset, lm.width, lm.height);
    }
    constexpr std::size_t kHead = 32;
    const formats::Mpq arc = formats::Mpq::open(std::move(bytes));
    const std::vector<std::uint8_t> head = arc.read_head("t3HeightMap", kHead);
    if (head.size() < kHead || std::string(head.begin(), head.begin() + 4) != "HMAP") throw std::runtime_error("start maps: no height map");
    const std::uint32_t w = word_at(head, 8), h = word_at(head, 12);
    const std::uint64_t cells = std::uint64_t(w) * h, body = arc.file_size("t3HeightMap") - kHead;
    if (!cells || body < cells || body % cells) throw std::runtime_error("start maps: bad height map size");
    std::string title;
    try {
        if (arc.contains("DocumentHeader")) title = doc_header_name(arc.read_file("DocumentHeader"));
    } catch (const std::exception&) {
    }
    std::string tileset;
    if (title.empty() && arc.contains("t3Terrain.xml")) tileset = formats::parse_terrain_tileset(arc.read_file("t3Terrain.xml"));
    return map_label(path, title, tileset, w, h);
}

MapRead name_store_map(const casc::Storage& store, const std::string& path, std::string& name) {
    bool lost = false;
    try {
        std::vector<std::uint8_t> bytes = store.read_by_name(path, &lost);
        name = name_map_bytes(path, std::move(bytes));
        return lost ? MapRead::Unread : MapRead::Yes;
    } catch (const std::bad_alloc&) {
        return MapRead::Unread;
    } catch (const std::exception&) {
        return lost ? MapRead::Unread : MapRead::No;
    } catch (const casc::BlteEncrypted&) {
        return MapRead::No;
    }
}

int start_scan_threads() {
    if (std::getenv("OMC_START_SERIAL_OLD")) return 1;
    return std::clamp(int(std::thread::hardware_concurrency()) - 1, 1, 4);
}

std::vector<platform::MapEntry> scan_store_maps(const casc::Storage& store, int threads, StartProgress& progress, const MapNamer& namer) {
    const std::vector<CascMap> maps = discover_casc_maps(store);
    const std::size_t n = maps.size();
    std::vector<std::string> names(n);
    std::vector<char> good(n, 0);
    std::vector<std::exception_ptr> errors(n);
    progress.total.store(std::max(1, int(n)));
    if (!n) progress.done.store(1);
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next.fetch_add(1); i < n && !progress.cancel.load(); i = next.fetch_add(1)) {
            try {
                const MapRead got = namer(store, maps[i].path, names[i]);
                good[i] = got == MapRead::No || names[i].empty() ? 0 : 1;
                if (got == MapRead::Unread) progress.unread.fetch_add(1);
            } catch (...) {
                errors[i] = std::current_exception();
            }
            progress.done.fetch_add(1);
        }
    };
    std::vector<std::thread> helpers;
    const std::size_t want = std::min(n, std::size_t(std::max(1, threads)));
    try {
        while (helpers.size() + 1 < want) helpers.emplace_back(work);
    } catch (const std::exception&) {
    }
    work();
    for (std::thread& t : helpers) t.join();
    for (const std::exception_ptr& e : errors)
        if (e) std::rethrow_exception(e);
    std::vector<platform::MapEntry> out;
    if (progress.cancel.load()) return out;
    for (std::size_t i = 0; i < n; ++i) {
        if (!good[i]) continue;
        platform::MapEntry e;
        e.path = maps[i].path;
        e.casc = true;
        e.name = std::move(names[i]);
        out.push_back(std::move(e));
    }
    if (!std::getenv("OMC_MISSION_MATCH_OLD"))
        for (const CascMap& cm : discover_folder_maps(store)) {
            platform::MapEntry e;
            e.path = cm.path;
            e.casc = true;
            e.folder = true;
            e.name = "Campaign: " + cm.name;
            out.push_back(std::move(e));
        }
    return out;
}

StartJob::StartJob(std::function<void(StartProgress&)> work, int steps) {
    progress_.total.store(steps);
    thread_ = std::thread([this, work = std::move(work)] {
        render::frame_prof_muted() = true;
        try {
            work(progress_);
        } catch (...) {
            error_ = std::current_exception();
        }
        ready_.store(true);
    });
}

StartJob::~StartJob() {
    progress_.cancel.store(true);
    if (thread_.joinable()) thread_.join();
}

void StartJob::finish() {
    if (thread_.joinable()) thread_.join();
    if (error_) std::rethrow_exception(std::exchange(error_, nullptr));
}

float start_fraction(const StartProgress& maps, const StartProgress* menu) {
    const int menu_all = menu ? menu->total.load() : 0, menu_done = menu ? std::min(menu->done.load(), menu_all) : 0;
    const int maps_all = maps.total.load(), maps_done = std::min(maps.done.load(), maps_all);
    const int left = menu ? kStartFrameSteps : 0;
    const int all = menu_all + maps_all + left;
    return all > 0 && maps_all > 0 ? float(menu_done + maps_done) / float(all) : 0.0f;
}

void paint_start_progress(std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, float fraction) {
    rgba.assign(std::size_t(w) * h * 4, 0);
    const auto fill = [&](std::uint32_t x0, std::uint32_t y0, std::uint32_t x1, std::uint32_t y1, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        for (std::uint32_t y = y0; y < std::min(y1, h); ++y)
            for (std::uint32_t x = x0; x < std::min(x1, w); ++x) {
                std::uint8_t* p = &rgba[(std::size_t(y) * w + x) * 4];
                p[0] = r;
                p[1] = g;
                p[2] = b;
                p[3] = 255;
            }
    };
    fill(0, 0, w, h, 10, 14, 22);
    const std::uint32_t x0 = w / 4, x1 = w - w / 4, y0 = h * 3 / 4, y1 = y0 + std::max<std::uint32_t>(2, h / 90);
    fill(x0, y0, x1, y1, 14, 28, 52);
    fill(x0, y0, x0 + std::uint32_t(float(x1 - x0) * std::clamp(fraction, 0.0f, 1.0f) + 0.5f), y1, 90, 208, 255);
}

}

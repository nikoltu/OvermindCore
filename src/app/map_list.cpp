#include "omc/app/map_list.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>
#include <utility>

#include "omc/app/casc_maps.hpp"
#include "omc/app/front_end.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/formats/map_file.hpp"
#include "omc/platform/file.hpp"

namespace fs = std::filesystem;

namespace omc::app {

namespace {

constexpr int kSearchDepth = 4;

std::vector<std::uint8_t> read_bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool is_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string parent_folder(const std::string& path) {
    const std::size_t end = path.find_last_of("/\\");
    if (end == std::string::npos || end == 0) return std::string();
    const std::size_t start = path.find_last_of("/\\", end - 1);
    return detail::lower(path.substr(start == std::string::npos ? 0 : start + 1, end - (start == std::string::npos ? 0 : start + 1)));
}

bool is_map_file(const std::string& path) {
    return detail::ends_with_ci(path, install_ids::kMapExtension) || detail::ends_with_ci(path, install_ids::kOnlineMapExtension);
}

std::vector<fs::path> map_files(const fs::path& root, const fs::path& skip, int depth) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    while (!ec && it != end) {
        std::error_code e2;
        if (it->is_directory(e2)) {
            if (it.depth() >= depth || (!skip.empty() && fs::equivalent(it->path(), skip, e2))) it.disable_recursion_pending();
        } else if (it->is_regular_file(e2) && is_map_file(omc::platform::u8string(it->path()))) {
            out.push_back(it->path());
        }
        it.increment(ec);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool opens_as_map(const std::vector<std::uint8_t>& bytes) {
    try {
        const formats::MapFile m = formats::MapFile::open(bytes);
        return m.info().width > 0 && m.info().height > 0;
    } catch (const std::exception&) {
        return false;
    }
}

bool write_new(const fs::path& to, const std::vector<std::uint8_t>& bytes) {
    fs::path part = to;
    part += ".part";
    std::error_code ec;
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        f.close();
        if (!f) {
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, to, ec);
    if (!ec) return true;
    std::error_code gone;
    fs::remove(part, gone);
    return false;
}

std::function<std::string()>& import_picker() {
    static std::function<std::string()> p;
    return p;
}

std::map<std::string, MapKind>& kind_cache() {
    static std::map<std::string, MapKind> c;
    return c;
}

}

const char* map_kind_label(MapKind kind) {
    switch (kind) {
        case MapKind::Melee: return "Official melee";
        case MapKind::Ladder: return "Ladder";
        case MapKind::Custom: return "Custom melee";
        case MapKind::Ums: return "Use map settings";
        case MapKind::Arcade: return "Arcade";
        case MapKind::Campaign: return "Campaign";
        default: return "Unknown kind";
    }
}

bool script_sets_up_melee(const std::vector<std::uint8_t>& script) {
    bool resources = false, units = false;
    const std::size_t n = script.size();
    const auto at = [&script, n](std::size_t i) { return i < n ? char(script[i]) : '\0'; };
    for (std::size_t i = 0; i < n;) {
        const char c = at(i);
        if (c == '/' && at(i + 1) == '/') {
            while (i < n && at(i) != '\n') ++i;
        } else if (c == '"') {
            for (++i; i < n && at(i) != '"' && at(i) != '\n'; ++i)
                if (at(i) == '\\') ++i;
            ++i;
        } else if (is_word(c)) {
            std::string word;
            while (i < n && is_word(at(i))) word += at(i++);
            std::size_t j = i;
            while (j < n && std::isspace(script[j])) ++j;
            if (at(j) != '(') continue;
            resources = resources || word == "MeleeInitResources";
            units = units || word == "MeleeInitUnits";
        } else {
            ++i;
        }
    }
    return resources && units;
}

MapKind classify_map(const MapFacts& f) {
    std::string path = detail::lower(f.path);
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.find(std::string(install_ids::kCampaignExtension) + "/") != std::string::npos) return MapKind::Campaign;
    if (!f.script) return MapKind::Unknown;
    if (f.melee_setup) {
        if (f.installed) return MapKind::Melee;
        return parent_folder(path).rfind("ladder", 0) == 0 ? MapKind::Ladder : MapKind::Custom;
    }
    return detail::ends_with_ci(path, install_ids::kOnlineMapExtension) ? MapKind::Arcade : MapKind::Ums;
}

MapKind read_map_kind(const std::string& path, bool installed, std::vector<std::uint8_t> archive) {
    MapFacts f;
    f.path = path;
    f.installed = installed;
    try {
        const formats::Mpq arc = formats::Mpq::open(std::move(archive));
        if (arc.contains("MapScript.galaxy")) {
            f.melee_setup = script_sets_up_melee(arc.read_file("MapScript.galaxy"));
            f.script = true;
        }
    } catch (const std::exception&) {
        f.script = false;
    }
    return classify_map(f);
}

std::string imported_maps_dir(const std::string& config_file) {
    if (config_file.empty()) return std::string();
    const std::size_t cut = config_file.find_last_of("/\\");
    return (cut == std::string::npos ? std::string(".") : config_file.substr(0, cut)) + "/maps";
}

std::vector<platform::MapEntry> imported_maps(const std::string& dir) {
    std::vector<platform::MapEntry> out;
    if (dir.empty()) return out;
    for (const fs::path& p : map_files(omc::platform::u8path(dir), fs::path(), kSearchDepth + 1)) {
        platform::MapEntry e;
        e.path = omc::platform::u8string(p);
        if (detail::ends_with_ci(e.path, install_ids::kOnlineMapExtension)) e.name = read_casc_map_name(read_bytes(p));
        if (e.name.empty()) e.name = omc::platform::u8string(p.stem());
        out.push_back(std::move(e));
    }
    std::stable_sort(out.begin(), out.end(), [](const platform::MapEntry& a, const platform::MapEntry& b) { return a.name < b.name; });
    return out;
}

int add_imported_maps(std::vector<platform::MapEntry>& list, const std::string& dir) {
    std::vector<platform::MapEntry> imported = imported_maps(dir);
    if (imported.empty()) return 0;
    std::multimap<std::uintmax_t, fs::path> listed;
    std::error_code ec;
    for (const platform::MapEntry& e : list) {
        if (e.casc || e.path.empty()) continue;
        const fs::path file = omc::platform::u8path(e.path);
        const std::uintmax_t size = fs::file_size(file, ec);
        if (!ec) listed.emplace(size, file);
    }
    int added = 0;
    for (platform::MapEntry& e : imported) {
        const fs::path file = omc::platform::u8path(e.path);
        const std::uintmax_t size = fs::file_size(file, ec);
        if (ec) continue;
        const auto same = listed.equal_range(size);
        if (same.first != same.second) {
            const std::vector<std::uint8_t> bytes = read_bytes(file);
            if (std::any_of(same.first, same.second, [&bytes](const auto& other) { return read_bytes(other.second) == bytes; })) continue;
        }
        listed.emplace(size, file);
        list.push_back(std::move(e));
        ++added;
    }
    return added;
}

MapImport import_maps(const std::string& from, const std::string& to) {
    MapImport r;
    if (from.empty() || to.empty()) return r;
    std::error_code ec;
    fs::path source = omc::platform::u8path(from);
    if (!source.has_filename()) source = source.parent_path();
    const fs::path target = omc::platform::u8path(to);
    if (fs::equivalent(source, target, ec)) return r;
    for (const fs::path& file : map_files(source, target, kSearchDepth)) {
        const std::vector<std::uint8_t> bytes = read_bytes(file);
        if (!opens_as_map(bytes)) {
            ++r.refused;
            continue;
        }
        const fs::path folder = target / source.filename() / file.lexically_relative(source).parent_path();
        fs::create_directories(folder, ec);
        fs::path place = folder / file.filename();
        bool known = false;
        for (int n = 2; fs::exists(place, ec); ++n) {
            known = read_bytes(place) == bytes;
            if (known) break;
            fs::path name = file.stem();
            name += " (" + std::to_string(n) + ")";
            name += file.extension();
            place = folder / name;
        }
        if (known) {
            ++r.known;
        } else if (write_new(place, bytes)) {
            ++r.added;
            r.files.push_back(omc::platform::u8string(place));
        } else {
            ++r.refused;
        }
    }
    return r;
}

std::string import_summary(const MapImport& r) {
    if (!r.added && !r.known && !r.refused) return "No maps found in that folder.";
    std::string s = std::to_string(r.added) + (r.added == 1 ? " map imported" : " maps imported");
    if (r.known) s += ", " + std::to_string(r.known) + " already there";
    if (r.refused) s += ", " + std::to_string(r.refused) + " could not be read or copied";
    return s + ".";
}

void set_map_import_picker(std::function<std::string()> picker) { import_picker() = std::move(picker); }

bool map_kinds_old() {
    static const bool old = std::getenv("OMC_MAP_KINDS_OLD") != nullptr;
    return old;
}

namespace shell {

MapKind ShellCtx::map_kind(int index) {
    if (index < 0 || index >= int(fe.setup_.maps.size())) return MapKind::Unknown;
    const platform::MapEntry& e = fe.setup_.maps[std::size_t(index)];
    if (e.path.empty()) return MapKind::Unknown;
    const auto it = kind_cache().find(e.path);
    if (it != kind_cache().end()) return it->second;
    std::vector<std::uint8_t> bytes;
    if (!e.folder) try {
            bytes = e.casc ? fe.store_.read_by_name(e.path) : read_bytes(omc::platform::u8path(e.path));
        } catch (const std::exception&) {
            bytes.clear();
        }
    const MapKind kind = read_map_kind(e.path, e.casc, std::move(bytes));
    kind_cache()[e.path] = kind;
    return kind;
}

bool ShellCtx::map_kind_known(int index) const {
    return index >= 0 && index < int(fe.setup_.maps.size()) && kind_cache().count(fe.setup_.maps[std::size_t(index)].path) != 0;
}

bool ShellCtx::warm_map_kinds(int budget) {
    for (std::size_t i = 0; i < fe.setup_.maps.size(); ++i) {
        if (fe.setup_.maps[i].path.empty() || map_kind_known(int(i))) continue;
        if (budget-- <= 0) return false;
        map_kind(int(i));
    }
    return true;
}

bool ShellCtx::can_import_maps() const { return bool(import_picker()) && !config_file().empty(); }

void ShellCtx::import_maps() {
    if (!can_import_maps()) return;
    const std::string from = import_picker()();
    if (from.empty()) return;
    const std::string dir = imported_maps_dir(config_file());
    const MapImport r = omc::app::import_maps(from, dir);
    add_imported_maps(fe.setup_.maps, dir);
    r.added + r.known ? fx.toast(import_summary(r), false) : fx.warn(import_summary(r));
}

}

}

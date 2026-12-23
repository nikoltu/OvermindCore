#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/platform.hpp"

namespace omc::app {

enum class MapKind { Unknown, Melee, Ladder, Custom, Ums, Arcade, Campaign };

struct MapFacts {
    std::string path;
    bool installed = false;
    bool script = false;
    bool melee_setup = false;
};

const char* map_kind_label(MapKind kind);
bool script_sets_up_melee(const std::vector<std::uint8_t>& script);
MapKind classify_map(const MapFacts& facts);
MapKind read_map_kind(const std::string& path, bool installed, std::vector<std::uint8_t> archive);

struct MapImport {
    int added = 0;
    int known = 0;
    int refused = 0;
    std::vector<std::string> files;
};

std::string imported_maps_dir(const std::string& config_file);
std::vector<platform::MapEntry> imported_maps(const std::string& dir);
int add_imported_maps(std::vector<platform::MapEntry>& list, const std::string& dir);
MapImport import_maps(const std::string& from, const std::string& to);
std::string import_summary(const MapImport& result);

void set_map_import_picker(std::function<std::string()> picker);
bool map_kinds_old();

}

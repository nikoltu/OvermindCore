#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "omc/app/platform.hpp"
#include "omc/app/ui_icons.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

class MenuAhead;

struct MapSetup {
    using Docs = std::map<std::string, std::string>;
    static IconAtlas::Icon read_minimap(casc::Storage& store, const platform::MapEntry& e);
    static IconAtlas::Icon thumb_of(const IconAtlas::Icon& full);
    static int read_starts(casc::Storage& store, const platform::MapEntry& e);
    static IconAtlas::Icon read_preview(casc::Storage& store, const platform::MapEntry& e);
    static Docs read_docs(const platform::MapEntry& e);

    void set_list(std::vector<platform::MapEntry> list, const char* arena_label, const std::string& stored);
    const IconAtlas::Icon* preview(casc::Storage& store, int index);
    bool next_thumb();
    void warm_thumbs(casc::Storage& store, int budget);
    const IconAtlas::Icon* thumb(int index) const;
    int start_count(casc::Storage& store, int index);
    int authored_starts(casc::Storage& store, int index);
    int first_real(casc::Storage& store);
    void ask_first(casc::Storage& store);
    std::string display_name(int index);
    std::string doc_info(int index, const std::string& key);
    const platform::MapEntry* selected() const { return sel_map >= 0 && sel_map < int(maps.size()) ? &maps[std::size_t(sel_map)] : nullptr; }
    int by_title(const std::string& title) const;

    std::map<std::string, IconAtlas::Icon> thumb_cache;
    std::size_t thumb_cursor = 0;
    int custom_scroll = 0;
    std::map<std::string, IconAtlas::Icon> preview_cache;
    std::string preview_failed;
    std::vector<platform::MapEntry> maps;
    int sel_map = 0;
    int map_scroll = 0;
    std::map<std::string, Docs> map_docs;
    std::map<std::string, int> map_starts_cache;
    MenuAhead* ahead = nullptr;

private:
    const Docs* docs(const platform::MapEntry& e);
};

}

#pragma once

#include <string>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::data {
class StringTable;
}

namespace omc::app {

struct CollectionItem {
    std::string id, name, note;
    char race = 0;
    bool owned = true;
};

// One row of a Collection or Co-op page with the extra fields the tab layouts need.
struct PageItem {
    std::string id, name, sub, info, unit, thumb, large, icon;
    char race = 0;
    bool owned = true, is_default = false;
    std::vector<std::pair<std::string, std::string>> rows;
    std::vector<std::string> units, talents;
};

bool collection_free_only();
bool collection_portrait_free(bool hero, const std::string& unit_id);
const char* collection_unavailable_text();

enum class PageKind { Skins, Announcers, Emoticons, Consoles, Commanders, Count };

enum class CollectionKind { Sprays, TerranBanners, ZergBanners, ProtossBanners, RandomBanners, TerranDecals, ZergDecals, ProtossDecals, Skins, Announcers, Emoticons, Consoles, CoopCommanders, CoopMissions, Count };

class CollectionCatalog {
public:
    void load(const casc::Storage& store);
    bool ready() const { return loaded_; }
    const std::vector<CollectionItem>& items(CollectionKind k) const { return lists_[int(k)]; }
    const std::vector<PageItem>& pages(PageKind k) const { return pages_[int(k)]; }

private:
    void load_rewards(const casc::Storage& store, const data::StringTable& strings);
    void load_packs(const casc::Storage& store, const data::StringTable& strings, const char* file, const char* cls, CollectionKind k, const char* name_key);
    void load_skins(const casc::Storage& store, const data::StringTable& strings);
    void load_commanders(const casc::Storage& store, const data::StringTable& strings);
    void load_coop_missions(const data::StringTable& strings);
    void load_skin_pages(const casc::Storage& store, const data::StringTable& strings);
    void load_announcer_pages(const casc::Storage& store, const data::StringTable& strings);
    void load_emoticon_pages(const casc::Storage& store, const data::StringTable& strings);
    void load_console_pages(const casc::Storage& store, const data::StringTable& strings);
    void load_commander_pages(const casc::Storage& store, const data::StringTable& strings);

    bool loaded_ = false;
    std::vector<CollectionItem> lists_[int(CollectionKind::Count)];
    std::vector<PageItem> pages_[int(PageKind::Count)];
};

}  // namespace omc::app

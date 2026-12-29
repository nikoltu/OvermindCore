#include "omc/app/collection_data.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <cstdlib>
#include <set>

#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/strings.hpp"

namespace omc::app {

bool collection_free_only() {
    static const bool on = std::getenv("OMC_COLLECTION_FREE_OLD") == nullptr;
    return on;
}

bool collection_portrait_free(bool hero, const std::string& unit_id) {
    if (!collection_free_only()) return true;
    return !hero && (unit_id == "SCVPortrait" || unit_id == "DronePortrait" || unit_id == "ProbePortrait");
}

const char* collection_unavailable_text() { return "NOT AVAILABLE"; }

namespace {

const char* const kRoots[] = {"mods/core.sc2mod", "mods/liberty.sc2mod", "mods/swarm.sc2mod", "mods/void.sc2mod", "mods/starcoop/starcoop.sc2mod"};

std::vector<std::uint8_t> try_read(const casc::Storage& store, const std::string& name) {
    try {
        return store.read_by_name(name);
    } catch (const std::exception&) {
        return {};
    }
}

struct Entry {
    std::string id, parent, cls, unit;
    std::vector<std::pair<std::string, std::string>> flags;
    bool store_only = false;
    std::map<std::string, std::string> attrs, vals;
    std::vector<std::string> emoticons, units, talents;
};

std::string spaced(const std::string& id) {
    std::string out;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (c == '_') {
            out += ' ';
            continue;
        }
        if (i > 0 && std::isupper(static_cast<unsigned char>(c)) && !std::isupper(static_cast<unsigned char>(id[i - 1])) && id[i - 1] != '_') out += ' ';
        out += c;
    }
    return out;
}

void read_entries(const casc::Storage& store, const char* file, const char* cls, std::map<std::string, Entry>& out, std::vector<std::string>& order) {
    for (const char* root : kRoots) {
        const std::vector<std::uint8_t> x = try_read(store, std::string(root) + "/base.sc2data/GameData/" + file);
        if (x.empty()) continue;
        core::XmlNode doc;
        try {
            doc = core::xml_parse(x);
        } catch (const std::exception&) {
            continue;
        }
        for (const core::XmlNode& e : doc.children) {
            if (e.name != cls) continue;
            const std::string* id = e.attr("id");
            if (!id) continue;
            Entry& en = out[*id];
            if (en.id.empty()) order.push_back(*id);
            en.id = *id;
            en.cls = cls;
            if (const std::string* p = e.attr("parent")) en.parent = *p;
            if (const std::string* u = e.attr("unit")) en.unit = *u;
            for (const auto& kv : e.attrs) en.attrs[kv.first] = kv.second;
            for (const core::XmlNode& c : e.children) {
                if (const std::string* v = c.attr("value")) en.vals[c.name] = *v;
                if (c.name == "EmoticonArray" && c.attr("value")) en.emoticons.push_back(*c.attr("value"));
                if (c.name == "UnitArray" && c.attr("Unit")) en.units.push_back(*c.attr("Unit"));
                if (c.name == "TalentTreeArray") {
                    std::string t = c.attr_or("Talent", "");
                    for (const core::XmlNode& cc : c.children)
                        if (cc.name == "Talent") t = cc.attr_or("value", t);
                    if (!t.empty()) en.talents.push_back(t);
                }
                if (c.name == "ProductId") en.store_only = true;
                if (c.name == "Flags" && c.attr("index") && c.attr("value")) en.flags.emplace_back(*c.attr("index"), *c.attr("value"));
            }
        }
    }
}

bool flag(const std::map<std::string, Entry>& all, const Entry& e, const char* name) {
    bool v = false;
    std::vector<const Entry*> chain;
    const Entry* cur = &e;
    for (int i = 0; cur && i < 8; ++i) {
        chain.push_back(cur);
        const auto it = all.find(cur->parent);
        cur = it == all.end() ? nullptr : &it->second;
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        for (const auto& f : (*it)->flags)
            if (f.first == name) v = f.second != "0";
    return v;
}

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string base_name(std::string path) {
    for (char& c : path)
        if (c == '\\') c = '/';
    const std::size_t s = path.find_last_of('/');
    return lowered(s == std::string::npos ? path : path.substr(s + 1));
}

void replace_all(std::string& s, const std::string& from, const std::string& to) {
    for (std::size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
}

bool ends_with(const std::string& s, const std::string& tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }

std::string chain_val(const std::map<std::string, Entry>& all, const Entry& e, const char* name) {
    const Entry* cur = &e;
    for (int i = 0; cur && i < 10; ++i) {
        const auto v = cur->vals.find(name);
        if (v != cur->vals.end()) return v->second;
        const auto it = all.find(cur->parent);
        cur = it == all.end() ? nullptr : &it->second;
    }
    return {};
}

std::string chain_attr(const std::map<std::string, Entry>& all, const Entry& e, const char* name) {
    const Entry* cur = &e;
    for (int i = 0; cur && i < 10; ++i) {
        const auto v = cur->attrs.find(name);
        if (v != cur->attrs.end()) return v->second;
        const auto it = all.find(cur->parent);
        cur = it == all.end() ? nullptr : &it->second;
    }
    return {};
}

char race_word(const std::string& s) {
    if (s.find("Terran") != std::string::npos) return 'T';
    if (s.find("Zerg") != std::string::npos) return 'Z';
    if (s.find("Protoss") != std::string::npos) return 'P';
    return 0;
}

std::string race_name_lower(char r) { return r == 'T' ? "terran" : r == 'Z' ? "zerg" : r == 'P' ? "protoss" : "neutral"; }

std::string text(const data::StringTable& strings, const std::string& key, const std::string& fallback) {
    const std::string* v = strings.find(key);
    return v && !v->empty() ? *v : fallback;
}

struct SkinUnits {
    std::map<std::string, char> race;
    std::set<std::string> buildings;
};

SkinUnits skin_units(const std::map<std::string, Entry>& all, const std::vector<std::string>& ord) {
    SkinUnits out;
    for (const std::string& id : ord) {
        const Entry& e = all.at(id);
        std::string unit = e.unit;
        if (unit.empty() && e.attrs.count("default") && ends_with(id, "Base")) unit = id.substr(0, id.size() - 4);
        if (unit.empty()) continue;
        std::string chain = e.parent;
        const Entry* cur = &e;
        for (int i = 0; cur && i < 10; ++i) {
            const auto it = all.find(cur->parent);
            cur = it == all.end() ? nullptr : &it->second;
            if (cur) chain += cur->parent;
        }
        if (chain.find("Building") != std::string::npos) out.buildings.insert(unit);
        if (const char r = race_word(chain)) out.race.emplace(unit, r);
    }
    return out;
}

}

void CollectionCatalog::load_rewards(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> rewards;
    std::vector<std::string> order;
    read_entries(store, "RewardData.xml", "CRewardSpray", rewards, order);
    read_entries(store, "RewardData.xml", "CRewardRaceBanner", rewards, order);
    read_entries(store, "RewardData.xml", "CRewardDecal", rewards, order);
    for (const std::string& id : order) {
        const Entry& e = rewards[id];
        if (flag(rewards, e, "Hidden")) continue;
        if (!strings.find("Reward/Name/" + id)) continue;
        CollectionItem it;
        it.id = id;
        it.name = text(strings, "Reward/Name/" + id, spaced(id));
        it.owned = !collection_free_only() || e.attrs.count("default") || flag(rewards, e, "Default");
        CollectionKind k = CollectionKind::Sprays;
        if (e.cls == "CRewardRaceBanner" || e.cls == "CRewardDecal") {
            const bool banner = e.cls == "CRewardRaceBanner";
            const std::size_t us = id.find('_');
            const std::string race = us == std::string::npos ? std::string() : id.substr(us + 1, id.find('_', us + 1) - us - 1);
            if (race == "Terran") k = banner ? CollectionKind::TerranBanners : CollectionKind::TerranDecals, it.race = 'T';
            else if (race == "Zerg") k = banner ? CollectionKind::ZergBanners : CollectionKind::ZergDecals, it.race = 'Z';
            else if (race == "Protoss") k = banner ? CollectionKind::ProtossBanners : CollectionKind::ProtossDecals, it.race = 'P';
            else if (banner) k = CollectionKind::RandomBanners, it.race = 'R';
            else continue;
        }
        lists_[int(k)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_packs(const casc::Storage& store, const data::StringTable& strings, const char* file, const char* cls, CollectionKind k, const char* name_key) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, file, cls, all, ord);
    for (const std::string& id : ord) {
        if (id == "Dflt") continue;
        const Entry& e = all[id];
        CollectionItem it;
        it.id = id;
        std::string fallback = spaced(id);
        if (k == CollectionKind::Announcers) fallback = text(strings, "Character/Name/" + id + "Announcer", fallback);
        it.name = text(strings, std::string(name_key) + id, fallback);
        const bool dflt = e.attrs.count("default") || (e.vals.count("Default") && e.vals.at("Default") != "0") || ends_with(id, "_Default");
        it.owned = collection_free_only() ? dflt && !e.store_only : !e.store_only;
        if (!it.owned) it.note = collection_free_only() ? collection_unavailable_text() : "Sold in the store";
        lists_[int(k)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_skins(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "SkinData.xml", "CSkin", all, ord);
    for (const std::string& id : ord) {
        if (all[id].unit.empty() || !strings.find("Skin/Name/" + id) || text(strings, "Skin/Name/" + id, "").find("Collection") == 0) continue;
        CollectionItem it;
        it.id = id;
        it.name = text(strings, "Skin/Name/" + id, spaced(id));
        it.owned = !collection_free_only();
        lists_[int(CollectionKind::Skins)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_commanders(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "CommanderData.xml", "CCommander", all, ord);
    for (const std::string& id : ord) {
        CollectionItem it;
        it.id = id;
        std::string store_name = text(strings, "Commander/StoreName/" + id, id);
        if (store_name.compare(0, 11, "Commander: ") == 0) store_name = store_name.substr(11);
        it.name = text(strings, "Commander/Name/" + id, store_name);
        it.note = text(strings, "Commander/Description/" + id, "");
        it.owned = !collection_free_only() || !all[id].store_only;
        lists_[int(CollectionKind::CoopCommanders)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_coop_missions(const data::StringTable& strings) {
    std::vector<std::string> keys = strings.keys_with_prefix("Map/Name/AC_");
    std::sort(keys.begin(), keys.end());
    for (const std::string& k : keys) {
        CollectionItem it;
        it.id = k.substr(9);
        it.name = text(strings, k, it.id);
        lists_[int(CollectionKind::CoopMissions)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_skin_pages(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "SkinData.xml", "CSkin", all, ord);
    const SkinUnits units = skin_units(all, ord);
    for (const std::string& id : ord) {
        const Entry& e = all[id];
        if (e.attrs.count("default")) continue;
        std::string unit = e.unit;
        if (unit.empty() && ends_with(e.parent, "Base")) unit = e.parent.substr(0, e.parent.size() - 4);
        if (unit.empty()) continue;
        const std::string* nm = strings.find("Skin/Name/" + id);
        if (!nm || nm->empty() || nm->compare(0, 10, "Collection") == 0) continue;
        const auto rit = units.race.find(unit);
        if (rit == units.race.end() || units.buildings.count(unit)) continue;
        PageItem it;
        it.id = id;
        it.name = *nm;
        it.unit = unit;
        it.sub = text(strings, "Unit/Name/" + unit, spaced(unit));
        it.race = rit->second;
        it.info = text(strings, "Skin/Info/" + id, "");
        it.is_default = e.attrs.find("collection") == e.attrs.end();
        it.owned = collection_free_only() ? it.is_default && !e.store_only : !e.store_only;
        std::string icon = chain_val(all, e, "VariationIcon");
        replace_all(icon, "##unit##", lowered(unit));
        replace_all(icon, "##race##", race_name_lower(it.race));
        replace_all(icon, "##collection##", lowered(chain_attr(all, e, "collection")));
        it.icon = base_name(icon);
        pages_[int(PageKind::Skins)].push_back(std::move(it));
    }
}

void CollectionCatalog::load_announcer_pages(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "VoicePackData.xml", "CVoicePack", all, ord);
    std::vector<PageItem> list;
    for (const std::string& id : ord) {
        const Entry& e = all[id];
        PageItem it;
        it.id = id;
        it.is_default = id == "Default" || id == "Dflt";
        it.name = it.is_default ? "Default" : text(strings, "Character/Name/" + id + "Announcer", spaced(id));
        it.owned = collection_free_only() ? it.is_default && !e.store_only : !e.store_only;
        const std::string low = lowered(id);
        it.thumb = "sc2_ui_collection_announcers_thumb_" + (it.is_default ? std::string("standard") : low) + ".dds";
        const auto img = e.vals.find("ImageTexture");
        it.large = img != e.vals.end() ? base_name(img->second) : "sc2_ui_collection_announcers_large_" + (it.is_default ? std::string("standard") : low) + ".dds";
        it.info = text(strings, "VoicePack/Description/" + id, "");
        it.rows = {{"Terran", ""}, {"Zerg", ""}, {"Protoss", ""}, {"Phrase", ""}};
        list.push_back(std::move(it));
    }
    std::stable_sort(list.begin(), list.end(), [](const PageItem& a, const PageItem& b) { return a.is_default && !b.is_default; });
    const std::size_t first = list.size() && list.front().is_default ? 1 : 0;
    std::reverse(list.begin() + std::ptrdiff_t(first), list.end());
    pages_[int(PageKind::Announcers)] = std::move(list);
}

void CollectionCatalog::load_emoticon_pages(const casc::Storage& store, const data::StringTable& strings) {
    static const struct {
        const char* id;
        const char* cmd;
    } kCmd[] = {{"happy", ":)"}, {"sad", ":("}, {"angry", ":@"}, {"surprised", ":O"}, {"cool", "B-)"}, {"inlove", ":]"}, {"speechless", ":|"},
                {"rofl", ":D"}, {"silly", ":P"}, {"zipped", ":x"}, {"scared", ":S"}, {"sleepy", "|-)"}, {"thinking", ":-?"}, {"kiss", "(kiss)"}};
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "EmoticonPackData.xml", "CEmoticonPack", all, ord);
    std::vector<PageItem> list;
    for (const std::string& id : ord) {
        const Entry& e = all[id];
        if (e.attrs.count("default") && id != "Default") continue;
        PageItem it;
        it.id = id;
        it.is_default = id == "Default";
        it.name = it.is_default ? text(strings, "EmoticonPack/Name/Dflt", "Starter pack") : text(strings, "EmoticonPack/Name/" + id, spaced(id));
        it.owned = collection_free_only() ? it.is_default && !e.store_only : !e.store_only;
        it.info = text(strings, "EmoticonPack/Description/" + id, "");
        for (const std::string& em : e.emoticons) {
            std::string label = em;
            if (!label.empty()) label[0] = char(std::toupper(static_cast<unsigned char>(label[0])));
            std::string cmd = "(" + em + ")";
            for (const auto& k : kCmd)
                if (em == k.id) cmd = k.cmd;
            it.rows.emplace_back(label, cmd);
        }
        list.push_back(std::move(it));
    }
    std::reverse(list.begin() + std::ptrdiff_t(list.size() && list.front().is_default ? 1 : 0), list.end());
    pages_[int(PageKind::Emoticons)] = std::move(list);
}

void CollectionCatalog::load_console_pages(const casc::Storage& store, const data::StringTable& strings) {
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "ConsoleSkinData.xml", "CConsoleSkin", all, ord);
    std::vector<PageItem> list;
    for (const std::string& id : ord) {
        const Entry& e = all[id];
        if (e.attrs.count("default") || id == "Dflt") continue;
        const std::string asset = chain_attr(all, e, "assetname");
        std::string preview = chain_attr(all, e, "preview");
        if (preview.empty() || preview == "Bogus") preview = asset.empty() || asset == "Bogus" ? id : asset;
        const auto sub = [&](std::string v) {
            replace_all(v, "##id##", id);
            replace_all(v, "##assetname##", asset);
            replace_all(v, "##preview##", preview);
            return v;
        };
        PageItem it;
        it.id = id;
        const std::string race_attr = chain_attr(all, e, "race");
        it.race = race_attr.empty() ? race_word(id) : race_attr[0];
        if (!it.race) it.race = 'G';
        const std::string name_key = sub(chain_val(all, e, "Name"));
        const std::string* nm = name_key.empty() ? nullptr : strings.find(name_key);
        if (!nm) nm = strings.find("ConsoleSkin/Name/" + id);
        if (!nm && !asset.empty()) nm = strings.find("ConsoleSkin/Name/" + asset);
        it.name = nm ? *nm : spaced(id);
        it.is_default = ends_with(id, "_Default");
        it.owned = collection_free_only() ? it.is_default && !e.store_only : !e.store_only;
        const std::string* ds = strings.find(sub(chain_val(all, e, "Description")));
        if (!ds) ds = strings.find("ConsoleSkin/Description/" + id);
        it.info = ds ? *ds : "";
        it.thumb = base_name(sub(chain_val(all, e, "ThumbnailImage")));
        it.large = base_name(sub(chain_val(all, e, "FeaturedImage")));
        it.icon = "sc2_ui_collection_huds_thumb_" + lowered(id) + ".dds";
        list.push_back(std::move(it));
    }
    std::stable_sort(list.begin(), list.end(), [](const PageItem& a, const PageItem& b) { return a.is_default && !b.is_default; });
    pages_[int(PageKind::Consoles)] = std::move(list);
}

void CollectionCatalog::load_commander_pages(const casc::Storage& store, const data::StringTable& strings) {
    static const char* const kOrder[] = {"Raynor", "Kerrigan", "Artanis", "Swann", "Zagara", "Vorazun", "Karax", "Abathur", "Alarak",
                                         "Nova", "Stukov", "Fenix", "Dehaka", "Horner", "Tychus", "Zeratul", "Stetmann", "Mengsk"};
    std::map<std::string, Entry> all;
    std::vector<std::string> ord;
    read_entries(store, "CommanderData.xml", "CCommander", all, ord);
    for (const char* id : kOrder) {
        const auto f = all.find(id);
        if (f == all.end()) continue;
        const Entry& e = f->second;
        PageItem it;
        it.id = id;
        std::string store_name = text(strings, std::string("Commander/StoreName/") + id, id);
        if (store_name.compare(0, 11, "Commander: ") == 0) store_name = store_name.substr(11);
        it.name = text(strings, std::string("Commander/Name/") + id, store_name);
        const std::string race = chain_val(all, e, "Race");
        it.race = race.compare(0, 4, "Terr") == 0 ? 'T' : race.compare(0, 4, "Zerg") == 0 ? 'Z' : race.compare(0, 4, "Prot") == 0 ? 'P' : 0;
        it.sub = text(strings, std::string("Commander/Description/") + id, "");
        it.info = text(strings, std::string("Commander/Details/") + id, "");
        for (const std::string& u : e.units) it.units.push_back(text(strings, "Unit/Name/" + u, spaced(u)));
        it.talents = e.talents;
        it.owned = !collection_free_only() || !e.store_only;
        it.icon = "btn-commander-" + lowered(id) + ".dds";
        pages_[int(PageKind::Commanders)].push_back(std::move(it));
    }
}

void CollectionCatalog::load(const casc::Storage& store) {
    if (loaded_) return;
    loaded_ = true;
    data::StringTable strings;
    for (const char* root : kRoots) {
        const std::vector<std::uint8_t> s = try_read(store, std::string(root) + "/enus.sc2data/LocalizedData/GameStrings.txt");
        if (!s.empty()) strings.load(s);
    }
    load_rewards(store, strings);
    load_packs(store, strings, "VoicePackData.xml", "CVoicePack", CollectionKind::Announcers, "VoicePack/Name/");
    load_packs(store, strings, "EmoticonPackData.xml", "CEmoticonPack", CollectionKind::Emoticons, "EmoticonPack/Name/");
    load_packs(store, strings, "ConsoleSkinData.xml", "CConsoleSkin", CollectionKind::Consoles, "ConsoleSkin/Name/");
    load_skins(store, strings);
    load_commanders(store, strings);
    load_coop_missions(strings);
    load_skin_pages(store, strings);
    load_announcer_pages(store, strings);
    load_emoticon_pages(store, strings);
    load_console_pages(store, strings);
    load_commander_pages(store, strings);
}

}  // namespace omc::app

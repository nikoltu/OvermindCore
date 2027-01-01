#include "omc/data/catalog.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/casc/storage.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/formats/document_header.hpp"
#include "omc/data/melee_mods.hpp"

namespace omc::data {

static const std::vector<std::string>& melee_files() {
    static const std::vector<std::string> files{"UnitData.xml", "WeaponData.xml", "EffectData.xml", "AbilData.xml",
                       "BehaviorData.xml", "UpgradeData.xml", "ValidatorData.xml", "MoverData.xml",
                       "FootprintData.xml", "ButtonData.xml", "RequirementData.xml",
                       "RequirementNodeData.xml", "ActorData.xml",
                       "ConsoleSkinData.xml",
                       "ModelData.xml", "SoundData.xml",
                       "TerrainData.xml",
                       "LightData.xml",
                       "GameData.xml", "RaceData.xml",
                       "GameUIData.xml",
                       "CameraData.xml",
                       "AlertData.xml",
                       "CursorData.xml",
                       "SoundtrackData.xml",
                       "TurretData.xml",
                       "FoWData.xml",
                       "TargetSortData.xml"};
    return files;
}

void Catalog::load_melee(const casc::Storage& store) {
    load_files(store, melee_files());
    load_strings(store);
    load_hotkeys(store, {});
    load_assets(store);
    load_ai_scripts(store);
}

void Catalog::load_files(const casc::Storage& store,
                         const std::vector<std::string>& basenames) {
    load_skips_.clear();
    std::vector<std::string> names;
    for (const char* mod : kMeleeMods)
        for (const std::string& file : basenames)
            names.push_back(std::string("mods/") + mod + ".sc2mod/base.sc2data/GameData/" + file);
    ingest_named(store, names);
}

void Catalog::load_strings(const casc::Storage& store) {
    for (const char* mod : kMeleeMods) {
        std::string name = std::string("mods/") + mod +
                           ".sc2mod/enus.sc2data/LocalizedData/GameStrings.txt";
        try {
            strings_.load(store.read_by_name(name));
        } catch (const std::exception&) {
        }
    }
}

void Catalog::load_root_files(const casc::Storage& store,
                              const std::vector<std::string>& roots,
                              const std::vector<std::string>& basenames) {
    std::vector<std::string> names;
    for (const std::string& root : roots)
        for (const std::string& file : basenames) names.push_back(root + "/GameData/" + file);
    ingest_named(store, names);
}

static const char* const kCampaignFiles[] = {
    "UnitData.xml",     "WeaponData.xml",   "EffectData.xml",  "AbilData.xml",
    "BehaviorData.xml", "UpgradeData.xml",  "ValidatorData.xml", "MoverData.xml",
    "FootprintData.xml", "ButtonData.xml",  "RequirementData.xml", "RequirementNodeData.xml",
    "ActorData.xml",    "ModelData.xml",    "SoundData.xml",   "SoundtrackData.xml", "GameData.xml", "LightData.xml"};

static std::vector<std::string> campaign_files() {
    std::vector<std::string> files(std::begin(kCampaignFiles), std::end(kCampaignFiles));
    if (std::getenv("OMC_CAMPAIGN_LIGHT_OLD")) files.pop_back();
    return files;
}

std::optional<std::unordered_set<std::string>> Catalog::ids_in_roots(const casc::Storage& store, const std::vector<std::string>& roots) {
    std::vector<std::string> names;
    for (const std::string& root : roots)
        for (const std::string& file : campaign_files()) names.push_back(root + "/GameData/" + file);
    std::vector<std::unordered_set<std::string>> found(names.size());
    std::atomic<bool> sure{true};
    core::RowPool::instance().run(0, int(names.size()), 1, [&](int a, int b) {
        const auto space = [](std::uint8_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        for (std::size_t n = std::size_t(a); n < std::size_t(b); ++n) try {
                const std::vector<std::uint8_t> x = store.read_by_name(names[n]);
                for (std::size_t i = 1; i + 3 < x.size(); ++i) {
                    if (x[i] != 'i' || x[i + 1] != 'd' || !space(x[i - 1])) continue;
                    std::size_t p = i + 2;
                    while (p < x.size() && space(x[p])) ++p;
                    if (p >= x.size() || x[p] != '=') continue;
                    ++p;
                    while (p < x.size() && space(x[p])) ++p;
                    if (p >= x.size() || (x[p] != '"' && x[p] != '\'')) continue;
                    const std::uint8_t quote = x[p++];
                    std::string id;
                    for (; p < x.size() && x[p] != quote; ++p) id.push_back(char(x[p]));
                    if (id.find('&') != std::string::npos) sure = false;
                    found[n].insert(std::move(id));
                    i = p;
                }
            } catch (const std::exception&) {
            }
    });
    if (!sure) return std::nullopt;
    std::unordered_set<std::string> all;
    for (auto& f : found) all.merge(f);
    return all;
}

static std::string strings_name(const std::string& root) {
    const std::size_t slash = root.rfind('/');
    const bool data = slash != std::string::npos && root.find(".sc2data", slash) != std::string::npos;
    return (data ? root.substr(0, slash) : root) + "/enus.sc2data/LocalizedData/GameStrings.txt";
}

void Catalog::load_campaign(const casc::Storage& store,
                            const std::vector<std::string>& campaign_roots,
                            const std::string& mission_local_root) {
    load_melee(store);

    std::vector<std::string> basenames = campaign_files();
    std::vector<std::string> roots = campaign_roots;
    if (!mission_local_root.empty()) roots.push_back(mission_local_root);
    load_root_files(store, roots, basenames);

    for (const std::string& root : roots) {
        try {
            strings_.load(store.read_by_name(strings_name(root)));
        } catch (const std::exception&) {
        }
    }
}

void Catalog::load_missing_only(const casc::Storage& store, const std::vector<std::string>& roots) {
    std::vector<std::string> basenames = campaign_files();
    add_only_ = true;
    try {
        load_root_files(store, roots, basenames);
    } catch (...) {
        add_only_ = false;
        throw;
    }
    add_only_ = false;
}

std::vector<std::string> Catalog::dependency_data_roots(const casc::Storage& store,
                                                       const std::vector<std::string>& dependencies,
                                                       std::vector<std::string>* base_mods) {
    std::vector<std::string> roots;
    std::set<std::string> seen;
    std::function<void(const std::string&)> visit = [&](const std::string& dep) {
        const std::string key = formats::normalize_dependency_path(dep);
        if (key.empty() || !seen.insert(key).second) return;
        for (const char* mod : kMeleeMods)
            if (key == std::string("mods/") + mod + ".sc2mod") return;
        bool header = false;
        try {
            const std::vector<std::string> inner =
                formats::parse_document_dependencies(store.read_by_name(key + "/DocumentHeader"));
            header = true;
            for (const std::string& d : inner) visit(d);
        } catch (const std::exception&) {
        }
        if (!header) {
            for (std::size_t i = 1; i < std::size(kCampaignChain); ++i)
                if (key == kCampaignChain[i]) visit(kCampaignChain[i - 1]);
        }
        roots.push_back(key + "/base.sc2data");
    };
    for (const std::string& d : dependencies) visit(d);
    if (base_mods)
        for (const char* mod : kMeleeMods)
            if (mod == std::string_view("core") || seen.count(std::string("mods/") + mod + ".sc2mod")) base_mods->push_back(mod);
    return roots;
}

void Catalog::swap_data(DataSet& other) {
    families_.swap(other.families);
    family_order_.swap(other.family_order);
    consts_.swap(other.consts);
    singletons_.swap(other.singletons);
    tag_defaults_.swap(other.tag_defaults);
    tag_default_indexed_.swap(other.tag_default_indexed);
    std::swap(strings_, other.strings);
    std::swap(hotkeys_, other.hotkeys);
}

void Catalog::fill_from(const DataSet& other) {
    for (const auto& [family, order] : other.family_order) {
        const IdMap& from = other.families.at(family);
        IdMap& to = families_[family];
        std::vector<std::string>& ids = family_order_[family];
        for (const std::string& id : order)
            if (const auto it = from.find(id); it != from.end() && to.emplace(id, it->second).second) ids.push_back(id);
    }
    consts_.insert(other.consts.begin(), other.consts.end());
    singletons_.insert(other.singletons.begin(), other.singletons.end());
    tag_defaults_.insert(other.tag_defaults.begin(), other.tag_defaults.end());
    tag_default_indexed_.insert(other.tag_default_indexed.begin(), other.tag_default_indexed.end());
    strings_.fill_from(other.strings);
    hotkeys_.fill_from(other.hotkeys);
}

void Catalog::load_campaign_chain(const casc::Storage& store, const std::vector<std::string>& mods, const std::vector<std::string>& roots) {
    auto melee = std::make_shared<DataSet>();
    swap_data(*melee);
    try {
        std::vector<std::string> base;
        for (const std::string& mod : mods) base.push_back("mods/" + mod + ".sc2mod/base.sc2data");
        load_root_files(store, base, melee_files());
        load_root_files(store, roots, campaign_files());
        base.insert(base.end(), roots.begin(), roots.end());
        for (const std::string& root : base) {
            const std::string text = strings_name(root);
            try {
                strings_.load(store.read_by_name(text));
            } catch (const std::exception&) {
            }
            try {
                hotkeys_.load(store.read_by_name(text.substr(0, text.rfind('/') + 1) + "GameHotkeys.txt"));
            } catch (const std::exception&) {
            }
        }
        fill_from(*melee);
        mission_roots_ = std::move(base);
    } catch (...) {
        swap_data(*melee);
        throw;
    }
    melee_data_ = std::move(melee);
}

static bool keep_dependencies() {
    static const bool kOld = std::getenv("OMC_DEPENDENCY_KEEP_OLD") != nullptr ||
                             std::getenv("OMC_MAP_DEPENDENCY_OLD") != nullptr;
    return kOld;
}

std::size_t Catalog::load_dependencies(const casc::Storage& store, const std::vector<std::string>& dependencies, bool mission,
                                       const std::string& map_folder) {
    std::vector<std::string> fresh, mods;
    static const bool kMeleeDataOld = std::getenv("OMC_CAMPAIGN_DATA_OLD") != nullptr;
    static const bool kMapDataOld = std::getenv("OMC_MISSION_MAP_DATA_OLD") != nullptr;
    std::vector<std::string> roots = dependency_data_roots(store, dependencies, &mods);
    if (mission && !roots.empty() && !map_folder.empty() && !kMapDataOld) roots.push_back(map_folder + "/base.sc2data");
    if (mission && !roots.empty() && !kMeleeDataOld && !keep_dependencies()) {
        if (dependency_roots_loaded_ == roots) return 0;
        unload_dependencies();
        load_campaign_chain(store, mods, roots);
        dependency_roots_loaded_ = roots;
        forget_derived();
        return roots.size();
    }
    for (const std::string& root : roots)
        if (std::find(dependency_roots_loaded_.begin(), dependency_roots_loaded_.end(), root) ==
            dependency_roots_loaded_.end())
            fresh.push_back(root);
    if (fresh.empty()) return 0;
    load_missing_only(store, fresh);
    static const bool kNoStrings = std::getenv("OMC_DEPENDENCY_STRINGS_OLD") != nullptr;
    for (std::size_t i = fresh.size(); !kNoStrings && i-- > 0;) try {
            for (std::string& key : strings_.load_missing(store.read_by_name(strings_name(fresh[i])))) dependency_strings_.push_back(std::move(key));
        } catch (const std::exception&) {
        }
    dependency_roots_loaded_.insert(dependency_roots_loaded_.end(), fresh.begin(), fresh.end());
    if (!keep_dependencies()) forget_derived();
    return fresh.size();
}

std::size_t Catalog::unload_dependencies() {
    if (keep_dependencies() || dependency_roots_loaded_.empty()) return 0;
    if (melee_data_) {
        const std::size_t removed = dependency_roots_loaded_.size();
        swap_data(*melee_data_);
        melee_data_.reset();
        mission_roots_.clear();
        dependency_roots_loaded_.clear();
        forget_derived();
        return removed;
    }
    std::map<std::string, std::set<std::string>> added;
    for (const std::string& key : add_only_new_) {
        const std::size_t cut = key.find('\x1f');
        added[key.substr(0, cut)].insert(key.substr(cut + 1));
    }
    for (const auto& [family, ids] : added) {
        IdMap& entries = families_[family];
        std::vector<std::string>& order = family_order_[family];
        for (const std::string& id : ids) entries.erase(id);
        order.erase(std::remove_if(order.begin(), order.end(), [&ids = ids](const std::string& id) { return ids.count(id) != 0; }),
                    order.end());
        if (entries.empty()) families_.erase(family);
        if (order.empty()) family_order_.erase(family);
    }
    strings_.drop(dependency_strings_);
    dependency_strings_.clear();
    const std::size_t removed = add_only_new_.size();
    add_only_new_.clear();
    dependency_roots_loaded_.clear();
    forget_derived();
    return removed;
}

void Catalog::load_ai_scripts(const casc::Storage& store) {
    for (const char* race : {"Terran", "Protoss", "Zerg"})
        for (const char* tier : {"High", "VyHd"}) {
            const std::string path = std::string("mods/void.sc2mod/base.sc2data/TriggerLibs/") + race + "/" + race + tier + ".galaxy";
            try {
                const std::vector<std::uint8_t> b = store.read_by_name(path);
                ai_scripts_[path] = std::string(b.begin(), b.end());
            } catch (const std::exception&) {
            }
        }
}

void Catalog::load_assets(const casc::Storage& store) {
    static const bool kProductOld = std::getenv("OMC_ASSETS_PRODUCT_OLD") != nullptr;
    for (const char* mod : kMeleeMods) {
        for (const char* table : {"Assets.txt", "AssetsProduct.txt"}) {
            if (kProductOld && std::string(table) != "Assets.txt") continue;
            std::string name = std::string("mods/") + mod + ".sc2mod/base.sc2data/GameData/" + table;
            try {
                assets_.load(store.read_by_name(name));
            } catch (const std::exception&) {
            }
        }
    }
}

std::string Catalog::expand_entry_tokens(const std::string& family, const std::string& id,
                                         std::string v) const {
    if (v.find("##") == std::string::npos) return v;
    std::vector<std::pair<std::string, std::string>> tokens;
    std::string cur = id;
    for (int depth = 0; depth < 32 && !cur.empty(); ++depth) {
        const Entry* e = find(family, cur);
        if (!e) break;
        for (const auto& kv : e->attrs) {
            bool have = false;
            for (const auto& t : tokens)
                if (t.first == kv.first) { have = true; break; }
            if (!have) tokens.push_back(kv);
        }
        cur = e->parent;
    }
    for (const auto& t : tokens) {
        const std::string needle = "##" + t.first + "##";
        for (std::size_t p; (p = v.find(needle)) != std::string::npos;)
            v.replace(p, needle.size(), t.second);
    }
    return expand_id(std::move(v), id);
}

Catalog::ConsoleSkinModels Catalog::console_skin_models(const std::string& skin_id, const std::string& race) const {
    ConsoleSkinModels m;
    auto triple = [](const std::string& v, float (&out)[3]) {
        if (v.empty()) return;
        std::size_t i = 0;
        for (int k = 0; k < 3 && i <= v.size(); ++k) {
            const std::size_t c = v.find(',', i);
            const std::string field = v.substr(i, c == std::string::npos ? c : c - i);
            try {
                out[k] = std::stof(field);
            } catch (...) {
            }
            if (c == std::string::npos) break;
            i = c + 1;
        }
    };
    auto take = [&](const core::XmlNode& n, std::string& path, float (&pos)[3], float (&scl)[3]) {
        const std::string model = n.attr_or("Model", "");
        if (model.empty()) return;
        const std::string ref = expand_entry_tokens("CConsoleSkin", skin_id, model);
        path = race.empty() ? resolve_asset(ref) : resolve_asset(ref, race);
        triple(n.attr_or("Position", ""), pos);
        triple(n.attr_or("Scale", ""), scl);
    };
    for (const core::XmlNode& n : resolved("CConsoleSkin", skin_id)) {
        if (n.name == "MinimapPanelModel") take(n, m.minimap, m.minimap_pos, m.minimap_scale);
        else if (n.name == "InfoPanelModel") take(n, m.info, m.info_pos, m.info_scale);
        else if (n.name == "CommandPanelModel") take(n, m.command, m.command_pos, m.command_scale);
    }
    return m;
}

std::optional<std::string> Catalog::console_skin_featured_image(const std::string& skin_id) const {
    std::optional<std::string> img;
    for (const core::XmlNode& n : resolved("CConsoleSkin", skin_id))
        if (n.name == "FeaturedImage") {
            const std::string v = n.attr_or("value", "");
            if (!v.empty())
                img = resolve_asset(expand_entry_tokens("CConsoleSkin", skin_id, v));
        }
    return img;
}

std::optional<std::string> Catalog::button_display_name(const std::string& button_id) const {
    if (button_id.empty()) return std::nullopt;
    if (const auto text = written_text(button_id, "Name")) return text;
    if (const std::string* v = strings().find("Button/Name/" + button_id)) return *v;
    return std::nullopt;
}

static const std::string* hotkey_lookup(const StringTable& hk, const std::string& key, const std::string& suffix) {
    if (!suffix.empty())
        if (const std::string* v = hk.find(key + suffix)) return v;
    return hk.find(key);
}

static std::optional<std::string> button_hotkey_walk(const Catalog& cat, const StringTable& hk,
                                                     const std::string& face,
                                                     std::vector<std::string>& seen,
                                                     const std::string& suffix) {
    if (face.empty()) return std::nullopt;
    for (const std::string& s2 : seen)
        if (s2 == face) return std::nullopt;
    seen.push_back(face);
    const Catalog::Entry* e = cat.find("CButton", face);
    if (auto ref = cat.scalar("CButton", face, "Hotkey"); ref && !ref->empty())
        if (const std::string* v = hotkey_lookup(hk, *ref, suffix)) return *v;
    if (const std::string* v = hotkey_lookup(hk, "Button/Hotkey/" + face, suffix)) return *v;
    if (e && !e->parent.empty()) return button_hotkey_walk(cat, hk, e->parent, seen, suffix);
    return std::nullopt;
}

std::optional<std::string> Catalog::button_hotkey(const std::string& button_id, int row, int col) const {
    if (button_id.empty() || hotkeys().empty()) return std::nullopt;
    if (hotkey_grid_ && row >= 0 && col >= 0) {
        if (const std::string* v = hotkeys().find("Button/Hotkey/" + button_id + hotkey_suffix_)) return *v;
        const int slot = row * 5 + col;
        if (slot < 15) {
            char key[64];
            std::snprintf(key, sizeof key, "UI/Hotkey/CommandButton%02d", slot);
            if (const std::string* v = hotkeys().find(std::string(key) + hotkey_suffix_)) return *v;
        }
    }
    std::vector<std::string> seen;
    return button_hotkey_walk(*this, hotkeys(), button_id, seen, hotkey_suffix_);
}

void Catalog::load_hotkeys(const casc::Storage& store, const std::vector<std::string>& roots) {
    (void)roots;
    for (const char* mod : kMeleeMods) {
        std::string name = std::string("mods/") + mod +
                           ".sc2mod/enus.sc2data/LocalizedData/GameHotkeys.txt";
        try {
            hotkeys_.load(store.read_by_name(name));
        } catch (const std::exception&) {
        }
    }
}

std::optional<std::string> Catalog::unit_display_name(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    if (const std::string* v = strings().find("Unit/Name/" + unit_id)) return *v;
    static const bool kOwnNameOld = std::getenv("OMC_UNIT_PARENT_NAME_OLD") != nullptr;
    if (kOwnNameOld) return std::nullopt;
    if (const auto key = scalar("CUnit", unit_id, "Name"); key && !key->empty())
        if (const std::string* v = strings().find(*key); v && !v->empty()) return *v;
    std::string id = unit_id;
    for (int depth = 0; depth < 8; ++depth) {
        const Entry* e = find("CUnit", id);
        if (!e || e->parent.empty()) break;
        id = e->parent;
        if (const std::string* v = strings().find("Unit/Name/" + id)) return *v;
    }
    return std::nullopt;
}

std::optional<std::string> Catalog::button_tooltip(const std::string& button_id) const {
    if (button_id.empty()) return std::nullopt;
    const std::string* raw = strings().find("Button/Tooltip/" + button_id);
    const auto written = written_text(button_id, "Tooltip");
    if (written) raw = &*written;
    if (!raw || raw->empty()) return std::nullopt;
    std::string out;
    out.reserve(raw->size());
    for (std::size_t i = 0; i < raw->size();) {
        if ((*raw)[i] != '<') { out += (*raw)[i++]; continue; }
        const std::size_t end = raw->find('>', i);
        if (end == std::string::npos) { out += (*raw)[i++]; continue; }
        const std::string tag = raw->substr(i, end - i + 1);
        if (tag == "<n/>" || tag == "<N/>") out += '\n';
        i = end + 1;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    if (out.empty()) return std::nullopt;
    return out;
}

std::optional<std::string> Catalog::unit_life_armor_name(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    const auto key = scalar("CUnit", unit_id, "LifeArmorName");
    if (!key || key->empty()) return std::nullopt;
    if (const std::string* text = strings().find(*key); text && !text->empty()) return *text;
    return std::nullopt;
}

std::optional<std::string> Catalog::ability_display_name(const std::string& ability_id) const {
    if (ability_id.empty()) return std::nullopt;
    if (const std::string* v = strings().find("Abil/Name/" + ability_id)) return *v;
    return std::nullopt;
}

std::optional<std::string> Catalog::button_icon(const std::string& button_id) const {
    std::optional<std::string> icon;
    for (const core::XmlNode& n : resolved("CButton", button_id))
        if (n.name == "Icon") {
            const std::string v = n.attr_or("value", "");
            if (!v.empty()) icon = v;
        }
    return icon;
}

std::optional<std::string> Catalog::behavior_info_icon(const std::string& behavior_id) const {
    std::optional<std::string> icon;
    bool hidden = false;
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name == "InfoIcon") {
            const std::string v = n.attr_or("value", "");
            if (!v.empty()) icon = v;
        } else if (n.name == "InfoFlags" && n.attr_or("index", "") == "Hidden") {
            hidden = n.attr_or("value", "0") != "0";
        }
    }
    if (hidden) return std::nullopt;
    return icon;
}

std::optional<Catalog::CursorLook> Catalog::cursor_look(const std::string& cursor_id) const {
    CursorLook look;
    for (const core::XmlNode& n : resolved("CCursor", cursor_id)) {
        const std::string v = n.attr_or("value", "");
        if (v.empty()) continue;
        if (n.name == "Texture") look.texture = v;
        else if (n.name == "HotspotX") look.hotspot_x = std::atoi(v.c_str());
        else if (n.name == "HotspotY") look.hotspot_y = std::atoi(v.c_str());
    }
    if (look.texture.empty()) return std::nullopt;
    return look;
}

std::optional<std::string> Catalog::unit_hero_icon(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    (void)unit_render_scale(unit_id);
    const auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return std::nullopt;
    std::optional<std::string> hero, unit;
    for (const core::XmlNode& n : resolved("CActorUnit", it->second)) {
        if (n.name != "HeroIcon" && n.name != "UnitIcon") continue;
        const std::string v = n.attr_or("value", "");
        if (v.empty() || v.find("##") != std::string::npos) continue;
        (n.name == "HeroIcon" ? hero : unit) = v;
    }
    return hero ? hero : unit;
}

std::optional<std::string> Catalog::unit_wireframe_image(const std::string& unit_id) const {
    if (unit_id.empty()) return std::nullopt;
    (void)unit_render_scale(unit_id);
    auto it = actor_by_unit_.find(unit_id);
    if (it == actor_by_unit_.end()) return std::nullopt;
    for (const core::XmlNode& n : resolved("CActorUnit", it->second)) {
        if (n.name != "Wireframe") continue;
        for (const core::XmlNode& c : n.children)
            if (c.name == "Image") {
                const std::string v = c.attr_or("value", "");
                if (!v.empty()) return v;
            }
        const std::string v = n.attr_or("value", "");
        if (!v.empty()) return v;
    }
    return std::nullopt;
}

std::uint64_t Catalog::next_data_stamp() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

void Catalog::forget_derived() {
    data_stamp_ = next_data_stamp();
    resolved_cache_.clear();
    resolved_copies_.clear();
    burrowed_forms_.clear();
    weapon_switches_.clear();
    spawner_trained_.clear();
    calldown_ammo_.clear();
    hangar_fighters_.clear();
    power_field_links_.clear();
    range_rings_.clear();
    abil_rings_.clear();
    minimap_rings_.clear();
    actors_on_.clear();
    actor_by_unit_.clear();
    carded_cmds_.clear();
    spawner_trained_built_ = calldown_ammo_built_ = hangar_fighters_built_ = power_field_links_built_ = range_rings_built_ = false;
    actors_on_built_ = actor_by_unit_built_ = carded_cmds_built_ = false;
}

}

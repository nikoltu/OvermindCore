#include "omc/app/profile_data.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <set>

#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/strings.hpp"

namespace omc::app {
namespace {

const char* const kDataFiles[] = {
    "mods/core.sc2mod", "mods/liberty.sc2mod", "mods/libertymulti.sc2mod", "mods/swarm.sc2mod", "mods/swarmmulti.sc2mod", "mods/void.sc2mod",
    "mods/voidmulti.sc2mod", "mods/missionpacks/novacampaign.sc2mod", "mods/starcoop/starcoop.sc2mod", "campaigns/liberty.sc2campaign",
    "campaigns/swarm.sc2campaign", "campaigns/void.sc2campaign"};

const char* const kTopOrder[] = {"LibertyCampaign", "SwarmCampaign", "VoidCampaign", "MissionPacks", "CampaignAnniversary", "AlliedCommanders",
                                 "Multiplayer",     "CustomGames",   "CustomModMaps", "Arcade",       "Exploration"};

std::vector<std::uint8_t> try_read(const casc::Storage& store, const std::string& name) {
    try {
        return store.read_by_name(name);
    } catch (const std::exception&) {
        return {};
    }
}

std::string replace_id(std::string s, const std::string& id) {
    const std::string tag = "##id##";
    for (std::size_t at = s.find(tag); at != std::string::npos; at = s.find(tag, at + id.size())) s.replace(at, tag.size(), id);
    return s;
}

std::string plain(const std::string& in) {
    std::string out;
    bool tag = false;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '<') {
            tag = true;
            if (in.compare(i, 4, "<n/>") == 0) out += ' ';
        } else if (c == '>' && tag) tag = false;
        else if (!tag) out += c;
    }
    return out;
}

struct Raw {
    std::vector<const core::XmlNode*> nodes;
    std::string parent;
};

void field(const std::vector<const core::XmlNode*>& chain, const char* tag, std::string& out) {
    for (const core::XmlNode* n : chain)
        for (const core::XmlNode& c : n->children)
            if (c.name == tag && c.attr("value") && !c.attr("index")) out = *c.attr("value");
}

}  // namespace

std::string achievement_date(long long when) {
    const std::time_t t = std::time_t(when);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d/%d/%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100);
    return buf;
}

void AchievementCatalog::load(const casc::Storage& store) {
    if (!defs_.empty()) return;
    data::StringTable strings;
    std::vector<std::vector<std::uint8_t>> xml_files;
    for (const char* root : kDataFiles) {
        const std::string base = std::string(root) + "/";
        std::vector<std::uint8_t> x = try_read(store, base + "base.sc2data/GameData/AchievementData.xml");
        if (!x.empty()) xml_files.push_back(std::move(x));
        const std::vector<std::uint8_t> s = try_read(store, base + "enus.sc2data/LocalizedData/GameStrings.txt");
        if (!s.empty()) strings.load(s);
    }
    std::vector<core::XmlNode> docs;
    docs.reserve(xml_files.size());
    for (const std::vector<std::uint8_t>& x : xml_files) {
        try {
            docs.push_back(core::xml_parse(x));
        } catch (const std::exception&) {
        }
    }
    std::map<std::string, Raw> by_id;
    std::vector<std::string> order;
    std::vector<const core::XmlNode*> base_default;
    for (const core::XmlNode& doc : docs)
        for (const core::XmlNode& e : doc.children) {
            if (e.name != "CAchievement") continue;
            const std::string* id = e.attr("id");
            if (!id) {
                if (e.attr("default")) base_default.push_back(&e);
                continue;
            }
            Raw& r = by_id[*id];
            if (r.nodes.empty()) order.push_back(*id);
            r.nodes.push_back(&e);
            if (const std::string* p = e.attr("parent")) r.parent = *p;
        }
    for (const std::string& id : order) {
        std::vector<const core::XmlNode*> chain = base_default;
        std::vector<std::string> parents;
        for (std::string p = by_id[id].parent; !p.empty() && parents.size() < 8 && by_id.count(p); p = by_id[p].parent) parents.push_back(p);
        for (auto it = parents.rbegin(); it != parents.rend(); ++it)
            for (const core::XmlNode* n : by_id[*it].nodes) chain.push_back(n);
        for (const core::XmlNode* n : by_id[id].nodes) chain.push_back(n);
        if (by_id[id].nodes.front()->attr("default")) continue;
        AchievementDef d;
        d.id = id;
        std::string name = "Achievement/Name/##id##", desc = "Achievement/Description/##id##", cat, points = "10";
        field(chain, "Name", name);
        field(chain, "Description", desc);
        field(chain, "Category", cat);
        field(chain, "Points", points);
        std::string icon = "##id##";
        field(chain, "Icon", icon);
        d.icon = replace_id(icon, id);
        for (const core::XmlNode* n : chain)
            for (const core::XmlNode& c : n->children)
                if (c.name == "Flags" && c.attr("index") && *c.attr("index") == "Cloaked" && c.attr("value")) d.cloaked = *c.attr("value") != "0";
        d.name = plain(strings.resolve(replace_id(name, id)));
        d.description = plain(strings.resolve(replace_id(desc, id)));
        if (d.name.empty() || d.name == replace_id(name, id)) d.name = id;
        if (d.description == replace_id(desc, id)) d.description.clear();
        d.category = replace_id(cat, id);
        const std::string prefix = "Achievement/Category/";
        if (d.category.compare(0, prefix.size(), prefix) == 0) d.category = d.category.substr(prefix.size());
        d.points = std::atoi(points.c_str());
        if (d.category.empty()) continue;
        defs_.push_back(std::move(d));
    }
    std::set<std::string> seen;
    std::vector<std::string> keys;
    const auto add_key = [&](const std::string& k) {
        if (seen.insert(k).second) keys.push_back(k);
    };
    for (const AchievementDef& d : defs_) {
        std::string k;
        for (std::size_t i = 0; i <= d.category.size(); ++i)
            if (i == d.category.size() || d.category[i] == '/') {
                if (!k.empty()) add_key(k);
                if (i < d.category.size()) k += '/';
            } else k += d.category[i];
    }
    for (const std::string& k : keys) {
        AchievementCategory c;
        c.key = k;
        const std::string* n = strings.find("Achievement/Category/" + k);
        c.name = n ? *n : k.substr(k.find_last_of('/') == std::string::npos ? 0 : k.find_last_of('/') + 1);
        for (const AchievementDef& d : defs_)
            if (d.category == k || d.category.compare(0, k.size() + 1, k + "/") == 0) {
                c.points += d.points;
                ++c.count;
            }
        all_cats_.push_back(c);
    }
    for (const char* t : kTopOrder) {
        const AchievementCategory* c = category(t);
        if (!c) continue;
        AchievementCategory top = *c;
        for (const AchievementCategory& s : all_cats_)
            if (s.key.compare(0, top.key.size() + 1, top.key + "/") == 0 && s.key.find('/', top.key.size() + 1) == std::string::npos) top.sub.push_back(s.key);
        top_.push_back(std::move(top));
    }
}

const AchievementCategory* AchievementCatalog::category(const std::string& key) const {
    for (const AchievementCategory& c : all_cats_)
        if (c.key == key) return &c;
    return nullptr;
}

std::vector<const AchievementDef*> AchievementCatalog::in_category(const std::string& key) const {
    std::vector<const AchievementDef*> out;
    for (const AchievementDef& d : defs_)
        if (d.category == key) out.push_back(&d);
    return out;
}

std::string AchievementCatalog::category_name(const std::string& key) const {
    const AchievementCategory* c = category(key);
    return c ? c->name : key;
}

}  // namespace omc::app

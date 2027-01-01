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

bool terms_old() {
    static const bool old = std::getenv("OMC_AWARD_TERMS_OLD") != nullptr;
    return old;
}

bool child_old() {
    static const bool old = std::getenv("OMC_AWARD_CHILD_OLD") != nullptr;
    return old;
}

struct TermList {
    std::vector<std::string> ids;
    std::string shares;
};

std::vector<std::string> term_ids(const std::vector<const core::XmlNode*>& chain, const std::string& id, const char* table = "TermTable") {
    std::map<int, std::string> at;
    int next = 0;
    for (const core::XmlNode* n : chain)
        for (const core::XmlNode& c : n->children) {
            if (c.name != table) continue;
            const int slot = c.attr("index") ? std::atoi(c.attr("index")->c_str()) : next;
            next = std::max(next, slot + 1);
            const std::string* v = c.attr("value");
            for (const char* name : {"Link", "Term"})
                if (!v) v = c.attr(name);
            if (c.attr("removed") && *c.attr("removed") != "0") at.erase(slot);
            else if (v && !v->empty()) at[slot] = replace_id(*v, id);
        }
    std::vector<std::string> out;
    for (const auto& [slot, term] : at) out.push_back(term);
    if (out.empty()) out.push_back(id);
    return out;
}

void add_parts(std::map<std::string, AchievementTerm>& terms, const std::map<std::string, std::vector<std::string>>& children, const std::string& id,
               std::set<std::string>& done, std::set<std::string>& open) {
    const auto list = children.find(id);
    if (list == children.end() || !done.insert(id).second) return;
    open.insert(id);
    AchievementTerm& t = terms.at(id);
    for (const std::string& c : list->second) {
        const auto it = terms.find(c);
        if (it == terms.end() || open.count(c)) {
            t.sum = false;
            continue;
        }
        add_parts(terms, children, c, done, open);
        t.parts.push_back(it->second);
    }
    open.erase(id);
}

std::map<std::string, AchievementTerm> read_terms(const std::vector<core::XmlNode>& docs) {
    std::map<std::string, Raw> by_id;
    std::map<std::string, std::string> tag_of;
    std::vector<const core::XmlNode*> defaults;
    for (const core::XmlNode& doc : docs)
        for (const core::XmlNode& e : doc.children) {
            if (e.name.rfind("CAchievementTerm", 0) != 0) continue;
            const std::string* id = e.attr("id");
            if (!id) {
                if (e.attr("default")) defaults.push_back(&e);
                continue;
            }
            Raw& r = by_id[*id];
            r.nodes.push_back(&e);
            tag_of.emplace(*id, e.name);
            if (const std::string* p = e.attr("parent")) r.parent = *p;
        }
    std::map<std::string, AchievementTerm> out;
    std::map<std::string, std::vector<std::string>> children;
    for (const auto& [id, raw] : by_id) {
        std::vector<const core::XmlNode*> chain;
        for (const core::XmlNode* n : defaults)
            if (n->name == "CAchievementTerm" || n->name == tag_of[id]) chain.push_back(n);
        std::vector<std::string> parents;
        for (std::string p = raw.parent; !p.empty() && parents.size() < 8 && by_id.count(p); p = by_id.at(p).parent) parents.push_back(p);
        for (auto it = parents.rbegin(); it != parents.rend(); ++it)
            for (const core::XmlNode* n : by_id.at(*it).nodes) chain.push_back(n);
        for (const core::XmlNode* n : raw.nodes) chain.push_back(n);
        AchievementTerm t;
        t.id = id;
        std::string quantity = "1";
        field(chain, "Quantity", quantity);
        field(chain, "Compare", t.compare);
        field(chain, child_old() ? "Achievement" : "Child", t.achievement);
        t.achievement = replace_id(t.achievement, id);
        if (!child_old()) {
            for (const core::XmlNode* n : chain)
                for (const core::XmlNode& c : n->children)
                    if (c.name == "Flags" && c.attr("index") && *c.attr("index") == "Persist" && c.attr("value")) t.persist = *c.attr("value") != "0";
            t.combined = tag_of[id] == "CAchievementTermCombine";
            if (t.combined) {
                std::string type;
                field(chain, "Type", type);
                t.sum = type == "ValueAdd";
                children[id] = term_ids(chain, id, "ChildTable");
            }
        }
        t.quantity = std::atoll(quantity.c_str());
        out.emplace(id, std::move(t));
    }
    std::set<std::string> done, open;
    for (const auto& [id, list] : children) add_parts(out, children, id, done, open);
    return out;
}

bool holds(const AchievementTerm& t, long long have) {
    if (t.compare == "EQ") return have == t.quantity;
    if (t.compare == "NE") return have != t.quantity;
    if (t.compare == "GT") return have > t.quantity;
    if (t.compare == "LT") return have < t.quantity;
    if (t.compare == "LE") return have <= t.quantity;
    return t.compare == "GE" && have >= t.quantity;
}

using Counts = std::map<std::string, std::int64_t>;
using Earned = std::function<bool(const std::string&)>;

bool counted(const AchievementTerm& t, const Counts& counts, const Earned& earned, long long& have) {
    if (!t.achievement.empty()) {
        have = earned(t.achievement) ? 1 : 0;
        return have != 0;
    }
    if (!t.combined) {
        const auto it = counts.find(t.id);
        have = it == counts.end() ? 0 : it->second;
        return it != counts.end();
    }
    have = 0;
    bool any = false;
    for (const AchievementTerm& part : t.parts) {
        long long n = 0;
        any = counted(part, counts, earned, n) || any;
        have += n;
    }
    return any && t.sum;
}

}  // namespace

AchievementCount achievement_count(const AchievementDef& d, const std::map<std::string, std::int64_t>& counts,
                                   const std::function<bool(const std::string&)>& earned) {
    AchievementCount out;
    int reached = 0;
    for (const AchievementTerm& t : d.terms) {
        long long have = 0;
        if (counted(t, counts, earned, have) && (!t.achievement.empty() || holds(t, have))) ++reached;
    }
    const int all = int(d.terms.size()), need = d.enough > 0 ? d.enough : all;
    out.done = need > 0 && reached >= need && (d.enough > 0 || !d.unknown_terms);
    out.have = reached;
    out.need = need;
    if (all == 1 && d.terms[0].achievement.empty()) {
        out.need = d.terms[0].quantity;
        counted(d.terms[0], counts, earned, out.have);
    }
    out.have = std::min(out.have, out.need);
    return out;
}

std::string achievement_date(long long when) {
    const std::time_t t = std::time_t(when);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d/%d/%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100);
    return buf;
}

void AchievementCatalog::load(const casc::Storage& store) {
    if (!defs_.empty()) return;
    data::StringTable strings;
    std::vector<core::XmlNode> achievements, terms;
    const auto parse = [&store](const std::string& name, std::vector<core::XmlNode>& docs) {
        const std::vector<std::uint8_t> x = try_read(store, name);
        if (x.empty()) return;
        try {
            docs.push_back(core::xml_parse(x));
        } catch (const std::exception&) {
        }
    };
    for (const char* root : kDataFiles) {
        const std::string base = std::string(root) + "/";
        parse(base + "base.sc2data/GameData/AchievementData.xml", achievements);
        if (!terms_old()) parse(base + "base.sc2data/GameData/AchievementTermData.xml", terms);
        const std::vector<std::uint8_t> s = try_read(store, base + "enus.sc2data/LocalizedData/GameStrings.txt");
        if (!s.empty()) strings.load(s);
    }
    read(achievements, terms, strings);
}

void AchievementCatalog::read(const std::vector<core::XmlNode>& docs, const std::vector<core::XmlNode>& term_docs, const data::StringTable& strings) {
    if (!defs_.empty()) return;
    std::map<std::string, TermList> lists;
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
                if (c.name == "Flags" && c.attr("index") && c.attr("value")) {
                    if (*c.attr("index") == "Cloaked") d.cloaked = *c.attr("value") != "0";
                    if (*c.attr("index") == "Progress") d.progress = *c.attr("value") != "0";
                }
        TermList& list = lists[id];
        field(chain, "SharesTerms", list.shares);
        list.ids = term_ids(chain, id);
        std::string enough = "0";
        field(chain, "MinTermCount", enough);
        d.enough = std::atoi(enough.c_str());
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
    if (!terms_old()) {
        const std::map<std::string, AchievementTerm> known = read_terms(term_docs);
        for (AchievementDef& d : defs_) {
            std::string from = d.id;
            for (int hop = 0; hop < 8 && lists.count(lists[from].shares) && lists[from].shares != from; ++hop) from = lists[from].shares;
            for (const std::string& t : lists[from].ids)
                if (const auto it = known.find(t); it != known.end()) d.terms.push_back(it->second);
                else d.unknown_terms = true;
        }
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

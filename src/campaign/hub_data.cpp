#include "omc/campaign/hub_data.hpp"

#include <cerrno>
#include <cstdlib>
#include <exception>
#include <set>

#include "omc/core/xml.hpp"

namespace omc::campaign {

namespace {

using core::XmlNode;

constexpr int kMostDepth = 32;

template <typename T>
const T* by_id(const std::vector<T>& list, const std::string& id) {
    for (const T& t : list)
        if (t.id == id) return &t;
    return nullptr;
}

bool whole(const std::string& s, std::int64_t& out) {
    if (s.empty() || !(s[0] == '-' || (s[0] >= '0' && s[0] <= '9'))) return false;
    errno = 0;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno || end != s.c_str() + s.size()) return false;
    out = v;
    return true;
}

class Reader {
public:
    explicit Reader(HubLoad& out) : out_(out) {}

    void read(const XmlNode& root) {
        HubData& d = out_.data;
        if (number(root, "version", 0) != kHubDataVersion) {
            fail(root, "unsupported version");
            return;
        }
        d.campaign = text(root, "campaign");
        d.start = need(root, "start");
        d.difficulties = int(ranged(root, "difficulties", 0, 1, 100));
        d.default_difficulty = int(ranged(root, "difficulty", 1, 1, d.difficulties > 0 ? d.difficulties : 1));
        d.open = when(root, "Open");
        for (const XmlNode& n : root.children) {
            if (n.name == "Room") room(n);
            else if (n.name == "Conversation") content(n, HubContent::Kind::Conversation);
            else if (n.name == "News") content(n, HubContent::Kind::News);
            else if (n.name == "Picture") content(n, HubContent::Kind::Picture);
            else if (n.name == "Item") item(n);
            else if (n.name == "Mission") mission(n);
            else if (n.name != "Open") fail(n, "unknown element");
        }
        links();
    }

private:
    HubLoad& out_;
    std::set<std::string> ids_;
    std::set<std::string> rewards_;

    void fail(const XmlNode& n, const std::string& why) {
        const std::string* id = n.attr("id");
        note(n.name + (id ? " " + *id : std::string()) + ": " + why);
    }
    void note(std::string s) { out_.errors.push_back(std::move(s)); }

    std::string text(const XmlNode& n, const char* key) const { return n.attr_or(key, std::string()); }

    std::string need(const XmlNode& n, const char* key) {
        std::string v = text(n, key);
        if (v.empty()) fail(n, std::string("no ") + key);
        return v;
    }

    std::string own_id(const XmlNode& n) {
        std::string v = need(n, "id");
        if (!v.empty() && !ids_.insert(n.name == "News" || n.name == "Picture" ? "Conversation " + v : n.name + " " + v).second)
            fail(n, "id used twice");
        return v;
    }

    std::int64_t number(const XmlNode& n, const char* key, std::int64_t fallback) {
        const std::string* v = n.attr(key);
        std::int64_t out = fallback;
        if (v && !whole(*v, out)) fail(n, std::string("bad number in ") + key);
        return out;
    }

    std::int64_t ranged(const XmlNode& n, const char* key, std::int64_t fallback, std::int64_t lo, std::int64_t hi) {
        const std::int64_t v = number(n, key, fallback);
        if (v < lo || v > hi) {
            fail(n, std::string("number out of range in ") + key);
            return lo;
        }
        return v;
    }

    bool flag(const XmlNode& n, const char* key, bool fallback) {
        return ranged(n, key, fallback ? 1 : 0, 0, 1) != 0;
    }

    HubCond when(const XmlNode& n, const char* tag) {
        const std::vector<const XmlNode*> found = n.elements(tag);
        if (found.size() > 1) fail(n, std::string("more than one ") + tag);
        return found.empty() ? HubCond{} : cond(*found.front(), HubCond::Kind::All, 0);
    }

    HubCond cond(const XmlNode& n, HubCond::Kind kind, int depth) {
        using K = HubCond::Kind;
        HubCond c;
        c.kind = kind;
        if (depth > kMostDepth) {
            fail(n, "conditions nested too deep");
            return c;
        }
        if (kind == K::All || kind == K::Any || kind == K::Not) {
            static const std::pair<const char*, K> kNames[] = {
                {"All", K::All},       {"Any", K::Any},       {"Not", K::Not},   {"Finished", K::Mission}, {"FinishedCount", K::Missions},
                {"ArcCount", K::Arcs}, {"Owned", K::Owned},   {"Chosen", K::Choice}, {"Seen", K::Seen},    {"Value", K::Value},
                {"Balance", K::Balance}, {"Earned", K::Earned}};
            for (const XmlNode& k : n.children) {
                bool known = false;
                for (const auto& [name, kid] : kNames)
                    if (k.name == name) {
                        c.kids.push_back(cond(k, kid, depth + 1));
                        known = true;
                    }
                if (!known) fail(k, "unknown condition");
            }
            if (kind == K::Any && c.kids.empty()) fail(n, "empty condition");
            if (kind == K::Not && c.kids.size() != 1) fail(n, "needs exactly one condition");
            return c;
        }
        if (kind != K::Missions && kind != K::Arcs) c.id = need(n, "id");
        if (kind == K::Choice) c.is = need(n, "is");
        if (kind == K::Missions || kind == K::Arcs || kind == K::Value || kind == K::Balance || kind == K::Earned) {
            if (!n.attr("min") && !n.attr("max")) fail(n, "no min or max");
            c.min = number(n, "min", c.min);
            c.max = number(n, "max", c.max);
        }
        return c;
    }

    std::vector<HubEffect> effects(const XmlNode& n) {
        std::vector<HubEffect> out;
        for (const XmlNode& k : n.children) {
            if (k.name != "Set" && k.name != "Grant") continue;
            HubEffect e;
            e.kind = k.name == "Set" ? HubEffect::Kind::Set : HubEffect::Kind::Grant;
            e.id = need(k, "id");
            e.amount = number(k, "amount", 0);
            if (e.kind == HubEffect::Kind::Grant && e.amount < 0) fail(k, "negative amount");
            out.push_back(std::move(e));
        }
        return out;
    }

    void only(const XmlNode& n, std::initializer_list<const char*> tags) {
        for (const XmlNode& k : n.children) {
            bool known = false;
            for (const char* t : tags) known = known || k.name == t;
            if (!known) fail(n, "unknown element " + k.name);
        }
    }

    void room(const XmlNode& n) {
        only(n, {"When", "Spot"});
        HubRoom r;
        r.id = own_id(n);
        r.title = text(n, "title");
        r.scene = text(n, "scene");
        r.when = when(n, "When");
        for (const XmlNode* s : n.elements("Spot")) {
            only(*s, {"When", "Target"});
            HubSpot spot;
            spot.id = own_id(*s);
            spot.title = text(*s, "title");
            spot.model = text(*s, "model");
            spot.anchor = text(*s, "anchor");
            spot.character = flag(*s, "character", false);
            spot.newest_first = flag(*s, "newest_first", false);
            spot.when = when(*s, "When");
            for (const XmlNode* t : s->elements("Target")) {
                only(*t, {"When"});
                HubTarget g;
                const std::string kind = need(*t, "kind");
                if (kind == "content") g.kind = HubTarget::Kind::Content;
                else if (kind == "missions") g.kind = HubTarget::Kind::Missions;
                else if (kind == "shop") g.kind = HubTarget::Kind::Shop;
                else if (kind == "room") g.kind = HubTarget::Kind::Room;
                else fail(*t, "unknown kind " + kind);
                if (g.kind != HubTarget::Kind::Missions) g.id = need(*t, "id");
                g.when = when(*t, "When");
                spot.targets.push_back(std::move(g));
            }
            if (spot.targets.empty()) fail(*s, "opens nothing");
            r.spots.push_back(std::move(spot));
        }
        out_.data.rooms.push_back(std::move(r));
    }

    void content(const XmlNode& n, HubContent::Kind kind) {
        only(n, {"When", "Line", "Option", "Set", "Grant"});
        HubContent c;
        c.kind = kind;
        c.id = own_id(n);
        c.title = text(n, "title");
        c.image = text(n, "image");
        c.movie = text(n, "movie");
        c.repeat = flag(n, "repeat", true);
        c.when = when(n, "When");
        for (const XmlNode* l : n.elements("Line")) {
            only(*l, {"When"});
            HubLine line;
            line.speaker = text(*l, "speaker");
            line.text = text(*l, "text");
            line.sound = text(*l, "sound");
            line.length_ms = ranged(*l, "length", 0, 0, std::numeric_limits<std::int32_t>::max());
            line.when = when(*l, "When");
            c.lines.push_back(std::move(line));
        }
        for (const XmlNode* o : n.elements("Option")) {
            only(*o, {"When", "Set", "Grant"});
            HubOption opt;
            opt.id = need(*o, "id");
            if (by_id(c.options, opt.id)) fail(*o, "id used twice");
            opt.text = text(*o, "text");
            opt.when = when(*o, "When");
            opt.effects = effects(*o);
            c.options.push_back(std::move(opt));
        }
        c.effects = effects(n);
        out_.data.contents.push_back(std::move(c));
    }

    void item(const XmlNode& n) {
        only(n, {"When"});
        HubItem i;
        i.id = own_id(n);
        i.shop = need(n, "shop");
        i.title = text(n, "title");
        i.text = text(n, "text");
        i.image = text(n, "image");
        i.grants = text(n, "grants");
        i.exclusive = text(n, "exclusive");
        i.cost = ranged(n, "cost", 0, 0, std::numeric_limits<std::int64_t>::max());
        i.resource = i.cost > 0 ? need(n, "resource") : text(n, "resource");
        i.when = when(n, "When");
        out_.data.items.push_back(std::move(i));
    }

    void mission(const XmlNode& n) {
        only(n, {"Objective", "Reward"});
        HubMission m;
        m.id = own_id(n);
        m.contact = text(n, "contact");
        m.briefing = text(n, "briefing");
        m.tech_title = text(n, "tech_title");
        m.tech_text = text(n, "tech_text");
        m.next = text(n, "next");
        m.skip_hub = flag(n, "skip_hub", false);
        m.last = flag(n, "last", false);
        m.replay = flag(n, "replay", true);
        for (const XmlNode* o : n.elements("Objective")) m.objectives.push_back({text(*o, "id"), text(*o, "text"), flag(*o, "primary", true)});
        for (const XmlNode* r : n.elements("Reward")) {
            HubReward w;
            w.id = need(*r, "id");
            if (!w.id.empty() && !rewards_.insert(w.id).second) fail(*r, "id used twice");
            w.resource = need(*r, "resource");
            w.text = text(*r, "text");
            w.amount = ranged(*r, "amount", 0, 0, std::numeric_limits<std::int64_t>::max());
            w.claimed_only = flag(*r, "claimed_only", false);
            w.on_replay = flag(*r, "on_replay", false);
            m.rewards.push_back(std::move(w));
        }
        out_.data.missions.push_back(std::move(m));
    }

    void refs(const HubCond& c, const std::string& where) {
        const HubData& d = out_.data;
        if (c.kind == HubCond::Kind::Owned && !d.item(c.id)) note(where + ": unknown item " + c.id);
        if (c.kind == HubCond::Kind::Seen && !d.content(c.id)) note(where + ": unknown content " + c.id);
        if (c.kind == HubCond::Kind::Choice) {
            const HubContent* t = d.content(c.id);
            if (!t || !by_id(t->options, c.is)) note(where + ": unknown choice " + c.id + " " + c.is);
        }
        for (const HubCond& k : c.kids) refs(k, where);
    }

    void links() {
        const HubData& d = out_.data;
        if (!d.start.empty() && !d.room(d.start)) note("Hub: unknown start room " + d.start);
        refs(d.open, "Open");
        for (const HubRoom& r : d.rooms) {
            refs(r.when, "Room " + r.id);
            for (const HubSpot& s : r.spots) {
                const std::string at = "Spot " + s.id;
                refs(s.when, at);
                for (const HubTarget& t : s.targets) {
                    refs(t.when, at);
                    if (t.kind == HubTarget::Kind::Room && !d.room(t.id)) note(at + ": unknown room " + t.id);
                    if (t.kind == HubTarget::Kind::Content && !d.content(t.id)) note(at + ": unknown content " + t.id);
                    if (t.kind == HubTarget::Kind::Shop) {
                        bool any = false;
                        for (const HubItem& i : d.items) any = any || i.shop == t.id;
                        if (!any) note(at + ": empty shop " + t.id);
                    }
                }
            }
        }
        for (const HubContent& c : d.contents) {
            refs(c.when, "Content " + c.id);
            for (const HubLine& l : c.lines) refs(l.when, "Content " + c.id);
            for (const HubOption& o : c.options) refs(o.when, "Content " + c.id);
        }
        for (const HubItem& i : d.items) refs(i.when, "Item " + i.id);
        for (const HubMission& m : d.missions)
            if (!m.briefing.empty() && !d.content(m.briefing)) note("Mission " + m.id + ": unknown briefing " + m.briefing);
    }
};

void mission_refs(const HubCond& c, const std::string& where, const CampaignFlow& flow, std::vector<std::string>& out) {
    if (c.kind == HubCond::Kind::Mission && !flow.mission(c.id) && !flow.find(c.id)) out.push_back(where + ": unknown mission " + c.id);
    for (const HubCond& k : c.kids) mission_refs(k, where, flow, out);
}

}

const HubRoom* HubData::room(const std::string& id) const { return by_id(rooms, id); }
const HubContent* HubData::content(const std::string& id) const { return by_id(contents, id); }
const HubItem* HubData::item(const std::string& id) const { return by_id(items, id); }
const HubMission* HubData::mission(const MissionId& id) const { return by_id(missions, id); }

HubLoad load_hub_xml(const std::string& xml) {
    HubLoad out;
    try {
        const XmlNode doc = core::xml_parse(xml);
        const XmlNode* root = doc.name == "Hub" ? &doc : nullptr;
        if (!root)
            for (const XmlNode& n : doc.children)
                if (n.name == "Hub") root = &n;
        if (root) Reader(out).read(*root);
        else out.errors.push_back("no Hub element");
    } catch (const std::exception& e) {
        out.errors.push_back(std::string("unreadable: ") + e.what());
    }
    return out;
}

std::vector<std::string> check_hub_missions(const HubData& d, const CampaignFlow& flow) {
    std::vector<std::string> out;
    for (const HubMission& m : d.missions) {
        if (!flow.mission(m.id)) out.push_back("Mission " + m.id + ": not in the campaign");
        if (!m.next.empty() && !flow.mission(m.next)) out.push_back("Mission " + m.id + ": unknown next mission " + m.next);
    }
    mission_refs(d.open, "Open", flow, out);
    for (const HubRoom& r : d.rooms) {
        mission_refs(r.when, "Room " + r.id, flow, out);
        for (const HubSpot& s : r.spots) {
            mission_refs(s.when, "Spot " + s.id, flow, out);
            for (const HubTarget& t : s.targets) mission_refs(t.when, "Spot " + s.id, flow, out);
        }
    }
    for (const HubContent& c : d.contents) {
        mission_refs(c.when, "Content " + c.id, flow, out);
        for (const HubLine& l : c.lines) mission_refs(l.when, "Content " + c.id, flow, out);
        for (const HubOption& o : c.options) mission_refs(o.when, "Content " + c.id, flow, out);
    }
    for (const HubItem& i : d.items) mission_refs(i.when, "Item " + i.id, flow, out);
    return out;
}

bool hub_true(const HubCond& c, const HubState& s, const CampaignFlow& flow) {
    using K = HubCond::Kind;
    const auto within = [&c](std::int64_t v) { return v >= c.min && v <= c.max; };
    switch (c.kind) {
        case K::All:
            for (const HubCond& k : c.kids)
                if (!hub_true(k, s, flow)) return false;
            return true;
        case K::Any:
            for (const HubCond& k : c.kids)
                if (hub_true(k, s, flow)) return true;
            return false;
        case K::Not: return c.kids.size() == 1 && !hub_true(c.kids.front(), s, flow);
        case K::Mission: return s.finished(c.id);
        case K::Missions: return within(std::int64_t(flow.count_completed(s.completed())));
        case K::Arcs: return within(flow.arcs_completed(s.completed()));
        case K::Owned: return s.owned.count(c.id) != 0;
        case K::Choice: {
            const auto it = s.choices.find(c.id);
            return it != s.choices.end() && it->second == c.is;
        }
        case K::Seen: return s.seen.count("content/" + c.id) != 0;
        case K::Value: {
            const auto it = s.values.find(c.id);
            return within(it == s.values.end() ? 0 : it->second);
        }
        case K::Balance: return within(s.amount(c.id));
        case K::Earned: return within(s.total(c.id));
    }
    return false;
}

}

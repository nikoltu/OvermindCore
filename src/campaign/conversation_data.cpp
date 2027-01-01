#include "omc/campaign/conversation_data.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>

namespace omc::campaign {

namespace {

constexpr long kLongestBlendMs = 60000;

std::string field(const core::XmlNode& n, const char* name) {
    if (const std::string* v = n.attr(name)) return *v;
    for (const core::XmlNode& c : n.children)
        if (c.name == name) return c.attr_or("value", "");
    return {};
}

std::int32_t milliseconds(const core::XmlNode& n, const char* name) {
    const std::string v = field(n, name);
    if (v.empty()) return -1;
    char* end = nullptr;
    const long ms = std::strtol(v.c_str(), &end, 10);
    return end == v.c_str() || ms < 0 ? -1 : std::int32_t(std::min(ms, kLongestBlendMs));
}

std::string object_of(const core::XmlNode& n, const char* index) {
    for (const core::XmlNode& c : n.children)
        if (c.name == "Objects" && c.attr_or("index", "") == index) return c.attr_or("value", "");
    return {};
}

bool lone_states_old() {
    const char* e = std::getenv("OMC_CONVERSATION_COUNT_OLD");
    return e && *e && *e != '0';
}

void tests_and_acts(const core::XmlNode& n, ConversationNode& out) {
    for (const core::XmlNode& c : n.children) {
        if (c.name != "Conditions" && c.name != "Actions") continue;
        const std::string state = field(c, "State"), index = field(c, "Index");
        if (state.empty() || (index.empty() && lone_states_old())) continue;
        const std::vector<std::string> args{index.empty() ? state : state + "|" + index, field(c, "Operation"), field(c, "Value")};
        if (c.name == "Conditions") {
            ConversationTest t;
            t.kind = "State";
            t.args = args;
            out.tests.push_back(std::move(t));
        } else {
            out.acts.push_back({"State", args});
        }
    }
}

using Items = std::map<std::string, const core::XmlNode*>;

bool make_node(const Items& items, const std::string& id, std::set<std::string>& used, int depth, ConversationNode& out) {
    const auto it = items.find(id);
    if (it == items.end() || depth > 32 || !used.insert(id).second) return false;
    const core::XmlNode& n = *it->second;
    out.id = id;
    if (n.name == "Lines") {
        out.kind = ConversationNodeKind::Line;
        out.speaker = object_of(n, "Speaker");
        out.camera = object_of(n, "Camera");
        out.text = field(n, "Text");
        out.sound = field(n, "Sound");
        out.animation = field(n, "AnimProps");
        out.blend_in_ms = milliseconds(n, "AnimBlendIn");
        out.blend_out_ms = milliseconds(n, "AnimBlendOut");
        out.look_at_type = field(n, "LookAtType");
    } else if (n.name == "Waits") {
        out.kind = ConversationNodeKind::Line;
        out.ticks = std::int32_t(std::atoi(field(n, "Duration").c_str()) * 16 / 1000);
    } else if (n.name == "Jumps") {
        out.kind = ConversationNodeKind::Jump;
        const std::string target = field(n, "Target");
        out.target = target.empty() ? std::string(kConversationEndTarget) : target;
    } else if (n.name == "Groups") {
        out.kind = ConversationNodeKind::Group;
        if (field(n, "LineSelection") == "Random" || !field(n, "ChoiceSelection").empty()) out.pick = ConversationPick::First;
        for (const core::XmlNode& c : n.children) {
            if (c.name != "Children") continue;
            ConversationNode child;
            if (make_node(items, c.attr_or("value", ""), used, depth + 1, child)) out.children.push_back(std::move(child));
        }
    } else {
        return false;
    }
    tests_and_acts(n, out);
    return true;
}

}

void ConversationDefs::add_catalog_xml(const std::vector<std::uint8_t>& xml) {
    const core::XmlNode root = core::xml_parse(xml);
    const core::XmlNode* cat = root.name == "Catalog" ? &root : nullptr;
    if (!cat)
        for (const core::XmlNode& c : root.children)
            if (c.name == "Catalog") cat = &c;
    if (!cat) return;
    for (const core::XmlNode& e : cat->children)
        if (e.name == "CConversation")
            if (const std::string* id = e.attr("id")) raw_[*id] = e;
}

bool ConversationDefs::build(const std::string& id, ConversationNode& out) const {
    const auto def = raw_.find(id);
    if (def == raw_.end()) return false;
    Items items;
    std::vector<std::string> roots;
    for (const core::XmlNode& e : def->second.children) {
        if (e.name == "RootItems") roots.push_back(e.attr_or("value", ""));
        else if (e.name == "Lines" || e.name == "Groups" || e.name == "Jumps" || e.name == "Waits") items[field(e, "Id")] = &e;
    }
    out = ConversationNode{};
    out.kind = ConversationNodeKind::Group;
    std::set<std::string> used;
    for (const std::string& r : roots) {
        ConversationNode child;
        if (make_node(items, r, used, 0, child)) out.children.push_back(std::move(child));
    }
    return !out.children.empty();
}

}

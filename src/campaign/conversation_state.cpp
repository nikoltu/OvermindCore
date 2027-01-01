#include "omc/campaign/conversation_state.hpp"
#include "omc/core/xml.hpp"

#include <cmath>
#include <cstdlib>

namespace omc::campaign {

namespace {

const std::string* field(const core::XmlNode& n, const std::string& key) {
    if (const std::string* a = n.attr(key)) return a;
    for (const core::XmlNode& c : n.children)
        if (c.name == key)
            if (const std::string* v = c.attr("value")) return v;
    return nullptr;
}

bool removed(const core::XmlNode& n) {
    const std::string* r = n.attr("removed");
    return r && *r == "1";
}

int position(const core::XmlNode& n) {
    const std::string* i = n.attr("index");
    if (!i || i->empty()) return -1;
    char* end = nullptr;
    const long v = std::strtol(i->c_str(), &end, 10);
    if (end == i->c_str() || *end) return -1;
    return int(v);
}

template <typename T, typename Make>
void apply_entry(std::vector<std::pair<std::string, T>>& list, const core::XmlNode& c, const Make& make) {
    const int pos = position(c);
    if (pos >= 0) {
        if (std::size_t(pos) >= list.size()) list.resize(std::size_t(pos) + 1);
        if (removed(c)) {
            list[std::size_t(pos)].first.clear();
            return;
        }
        if (const std::string* id = c.attr("Id")) list[std::size_t(pos)].first = *id;
        make(list[std::size_t(pos)].second, c);
        return;
    }
    const std::string id = c.attr_or("Id", "");
    for (auto& e : list)
        if (e.first == id) {
            make(e.second, c);
            return;
        }
    list.emplace_back(id, T{});
    make(list.back().second, c);
}

void apply_index(ConversationIndex& x, const core::XmlNode& n) {
    if (const std::string* v = field(n, "Id")) x.id = *v;
    if (const std::string* v = field(n, "Name")) x.name = *v;
    if (const std::string* v = field(n, "ImagePath")) x.image_path = *v;
    if (const std::string* v = field(n, "MoviePath")) x.movie_path = *v;
    if (const std::string* v = field(n, "ImageAttach")) x.attach_point = *v;
    if (const std::string* v = field(n, "Color")) x.color = *v;
    if (const std::string* v = field(n, "ImageEdge")) x.image_edge = *v == "Top" ? 0 : *v == "Left" ? 1 : *v == "Bottom" ? 2 : *v == "Right" ? 3 : std::atoi(v->c_str());
    for (const core::XmlNode& c : n.children) {
        if (c.name == "InfoText") {
            apply_entry(x.text, c, [](std::string& t, const core::XmlNode& e) {
                if (const std::string* v = e.attr("Text")) t = *v;
            });
        } else if (c.name == "InfoValue") {
            apply_entry(x.value, c, [](double& t, const core::XmlNode& e) {
                if (const std::string* v = e.attr("Value")) t = std::strtod(v->c_str(), nullptr);
            });
        } else if (c.name == "InfoUpgrade") {
            apply_entry(x.upgrade, c, [](std::string& t, const core::XmlNode& e) {
                if (const std::string* v = e.attr("Upgrade")) t = *v;
            });
        } else if (c.name == "InfoModel") {
            apply_entry(x.model, c, [](std::string& t, const core::XmlNode& e) {
                if (const std::string* v = e.attr("Model")) t = *v;
            });
        } else if (c.name == "InfoAbilCmd") {
            const std::string id = c.attr_or("Id", "");
            ConversationIndex::AbilCmd* a = nullptr;
            for (auto& e : x.abilcmd)
                if (e.id == id) a = &e;
            if (!a) {
                x.abilcmd.push_back({id, "", 0});
                a = &x.abilcmd.back();
            }
            if (const std::string* v = c.attr("Abil")) a->abil = *v;
            if (const std::string* v = c.attr("Cmd")) a->cmd = std::atoi(v->c_str());
        }
    }
}

}

void ConversationStates::add_catalog(const core::XmlNode& root) {
    const core::XmlNode* cat = root.name == "Catalog" ? &root : nullptr;
    if (!cat)
        for (const core::XmlNode& c : root.children)
            if (c.name == "Catalog") cat = &c;
    if (!cat) return;
    for (const core::XmlNode& s : cat->children) {
        if (s.name != "CConversationState") continue;
        const std::string* id = s.attr("id");
        if (!id || id->empty()) continue;
        Raw& r = raw_[*id];
        if (const std::string* p = s.attr("parent")) r.parent = *p;
        r.nodes.push_back(s);
    }
    resolved_.clear();
}

void ConversationStates::add_catalog_xml(const std::vector<std::uint8_t>& xml) { add_catalog(core::xml_parse(xml)); }

const ConversationStateDef* ConversationStates::resolve(const std::string& id, int depth) const {
    auto done = resolved_.find(id);
    if (done != resolved_.end()) return &done->second;
    auto it = raw_.find(id);
    if (it == raw_.end() || depth > 16) return nullptr;
    ConversationStateDef def;
    if (!it->second.parent.empty())
        if (const ConversationStateDef* p = resolve(it->second.parent, depth + 1)) def = *p;
    def.id = id;
    for (const core::XmlNode& n : it->second.nodes)
        for (const core::XmlNode& c : n.children) {
            if (c.name != "Indices") continue;
            const int pos = position(c);
            if (pos >= 0) {
                if (std::size_t(pos) >= def.indices.size()) def.indices.resize(std::size_t(pos) + 1);
                if (removed(c)) {
                    def.indices[std::size_t(pos)].removed = true;
                    continue;
                }
                apply_index(def.indices[std::size_t(pos)], c);
            } else {
                def.indices.emplace_back();
                apply_index(def.indices.back(), c);
            }
        }
    return &resolved_.emplace(id, std::move(def)).first->second;
}

const ConversationStateDef* ConversationStates::state(const std::string& id) const { return resolve(id, 0); }

int ConversationStates::mission_reward(const std::vector<std::string>& words) const {
    const auto credits = [](const ConversationIndex* x) {
        if (x && !x->removed)
            for (const auto& [id, thousands] : x->value)
                if (id == "Reward" && thousands > 0.0 && thousands < 1e6) return int(std::lround(thousands * 1000.0));
        return 0;
    };
    for (const std::string& w : words)
        if (const int n = credits(index(w))) return n;
    for (const std::string& w : words) {
        int found = 0, places = 0;
        for (const auto& kv : raw_)
            if (const int n = w.empty() ? 0 : credits(index(kv.first + "|" + w))) {
                found = n;
                ++places;
            }
        for (std::size_t i = 1, n = index_count(w); i <= n; ++i)
            if (const int c = credits(index(index_key(w, int(i))))) {
                found = c;
                ++places;
            }
        if (places == 1) return found;
    }
    return 0;
}

const ConversationIndex* ConversationStates::index(const std::string& state_index) const {
    const std::size_t bar = state_index.find('|');
    if (bar == std::string::npos) return nullptr;
    const ConversationStateDef* s = state(state_index.substr(0, bar));
    if (!s) return nullptr;
    const std::string id = state_index.substr(bar + 1);
    for (const ConversationIndex& x : s->indices)
        if (!x.removed && x.id == id) return &x;
    return nullptr;
}

std::size_t ConversationStates::index_count(const std::string& state_id) const {
    const ConversationStateDef* s = state(state_id);
    if (!s) return 0;
    std::size_t n = 0;
    for (const ConversationIndex& x : s->indices)
        if (!x.removed && !x.id.empty()) ++n;
    return n;
}

std::string ConversationStates::index_key(const std::string& state_id, int i) const {
    const ConversationStateDef* s = state(state_id);
    if (!s || i < 1) return std::string();
    int k = 1;
    for (const ConversationIndex& x : s->indices) {
        if (x.removed || x.id.empty()) continue;
        if (k++ == i) return state_id + "|" + x.id;
    }
    return std::string();
}

}

#include "omc/data/catalog.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

namespace {

std::atomic<int> g_catalog_shares{0};

std::recursive_mutex& share_mutex() {
    static std::recursive_mutex m;
    return m;
}

}

bool parse_tint_color(const std::vector<std::string>& args, TintColorArgs& out) {
    if (args.empty()) return false;
    std::size_t i = 0;
    std::string colour;
    if (!args[0].empty() && args[0][0] == '{') {
        for (; i < args.size(); ++i) {
            if (!colour.empty()) colour += ' ';
            colour += args[i];
            if (args[i].find('}') != std::string::npos) break;
        }
        if (i >= args.size()) return false;
        ++i;
        colour.erase(std::remove(colour.begin(), colour.end(), '{'), colour.end());
        colour.erase(std::remove(colour.begin(), colour.end(), '}'), colour.end());
    } else {
        colour = args[0];
        i = 1;
    }
    int r = 255, g = 255, b = 255;
    float hdr = 1.0f;
    const int n = std::sscanf(colour.c_str(), "%d,%d,%d %f", &r, &g, &b, &hdr);
    if (n < 3) return false;
    if (n < 4 || !(hdr >= 0.0f)) hdr = 1.0f;
    out.rgb = {float(r) / 255.0f * hdr, float(g) / 255.0f * hdr, float(b) / 255.0f * hdr};
    if (i < args.size()) {
        char* end = nullptr;
        const float t = std::strtof(args[i].c_str(), &end);
        if (end && end != args[i].c_str() && *end == '\0') {
            out.blend_s = t > 0.0f ? t : 0.0f;
            ++i;
        }
    }
    if (i < args.size() && (args[i] == "OneShot" || args[i] == "Bounce")) out.mode = args[i++];
    if (i < args.size() && args[i] != "{}") out.key = args[i];
    return true;
}

std::vector<std::string> Catalog::unlisted_families_;

CatalogShare::CatalogShare() { ++g_catalog_shares; }

CatalogShare::~CatalogShare() { --g_catalog_shares; }

void Catalog::ingest(const std::vector<uint8_t>& xml) {
    if (xml.empty()) return;
    merge(core::xml_parse(xml));
}

void Catalog::merge(XmlNode root) {
    if (root.name != "Catalog") return;
    for (XmlNode& e : root.children) {
        if (add_only_) {
            const std::string* aid = e.attr("id");
            if (e.name == "const" || e.name.empty() || !aid) continue;
            const std::string fam_name = family_of(e.name);
            const std::string key = fam_name + std::string(1, '\x1f') + *aid;
            const auto fit = families_.find(fam_name);
            const bool existed = fit != families_.end() && fit->second.find(*aid) != fit->second.end();
            if (existed && add_only_new_.find(key) == add_only_new_.end()) continue;
            add_only_new_.insert(key);
        }
        if (e.name == "const") {
            const std::string* cid = e.attr("id");
            const std::string* cv = e.attr("value");
            if (cid && cv) consts_[*cid] = *cv;
            continue;
        }
        if (e.name.empty()) continue;
        const std::string* id = e.attr("id");
        std::string family = family_of(e.name);
        if (!id) {
            auto& sing = singletons_[family];
            for (const XmlNode& field : e.children) sing.push_back(field);
            if (const std::string* d = e.attr("default"); d && *d == "1") {
                auto& defs = tag_defaults_[e.name];
                for (const XmlNode& field : e.children)
                    if (!field.attr("index")) defs.push_back(field);
                auto& idefs = tag_default_indexed_[e.name];
                for (const XmlNode& field : e.children)
                    if (field.attr("index")) idefs.push_back(field);
            }
            continue;
        }
        IdMap& fam = families_[family];
        if (fam.find(*id) == fam.end()) family_order_[family].push_back(*id);
        Entry& entry = fam[*id];
        entry.id = *id;
        entry.tag = e.name;
        if (const std::string* p = e.attr("parent")) entry.parent = *p;
        if (const std::string* d = e.attr("default"); d && *d == "1")
            entry.is_default = true;
        for (const auto& [k, v] : e.attrs) {
            bool found = false;
            for (auto& kv : entry.attrs)
                if (kv.first == k) { kv.second = v; found = true; break; }
            if (!found) entry.attrs.emplace_back(k, v);
        }
        const std::uint16_t decl = entry.decl_seen++;
        for (XmlNode& field : e.children) {
            if (field.name == "?token") {
                const std::string* tid = field.attr("id");
                const std::string* tval = field.attr("value");
                if (tid && tval && !tid->empty()) {
                    bool found = false;
                    for (auto& kv : entry.attrs)
                        if (kv.first == *tid) { kv.second = *tval; found = true; break; }
                    if (!found) entry.attrs.emplace_back(*tid, *tval);
                }
                continue;
            }
            entry.own.push_back(std::move(field));
            entry.own_decl.push_back(decl);
        }
    }
    resolved_cache_.clear();
    resolved_copies_.clear();
    burrowed_forms_.clear();
    weapon_switches_.clear();
}

const Catalog::Entry* Catalog::find(const std::string& family,
                                    const std::string& id) const {
    if (auto fit = families_.find(family); fit != families_.end())
        if (auto it = fit->second.find(id); it != fit->second.end()) return &it->second;
    return under_ ? under_->find(family, id) : nullptr;
}

std::vector<std::string> Catalog::ids(const std::string& family) const {
    if (under_) return under_->ids(family);
    auto oit = family_order_.find(family);
    if (oit == family_order_.end()) return {};
    return oit->second;
}

Catalog::FieldReadLog Catalog::authored_field_pairs() const {
    FieldReadLog out;
    for (const auto& [family, idmap] : families_)
        for (const auto& [id, e] : idmap)
            for (const XmlNode& n : e.own) out.emplace(family, n.name);
    return out;
}

const core::XmlNodeList& Catalog::resolved(const std::string& family, const std::string& id) const {
    const core::XmlNodeList& r = resolve_chain(family, id);
    if (field_touch_log_)
        for (const XmlNode& c : r) field_touch_log_->emplace(family, c.name);
    return r;
}

std::size_t Catalog::memory_bytes(std::size_t* entries, std::size_t* resolved_cache) const {
    std::size_t e = 0, r = 0;
    for (const auto& fam : families_)
        for (const auto& kv : fam.second) {
            e += sizeof(Entry) + 64 + kv.second.own.capacity() * sizeof(XmlNode);
            for (const XmlNode& n : kv.second.own) e += core::xml_node_heap_bytes(n);
        }
    for (const auto* m : {&singletons_, &tag_defaults_, &tag_default_indexed_})
        for (const auto& kv : *m)
            for (const XmlNode& n : kv.second) e += sizeof(XmlNode) + core::xml_node_heap_bytes(n);
    for (const auto& kv : resolved_cache_) r += 64 + kv.first.capacity() + kv.second.memory_bytes();
    for (const auto& kv : resolved_copies_)
        for (const XmlNode& n : kv.second) r += sizeof(XmlNode) + core::xml_node_heap_bytes(n);
    if (entries) *entries = e;
    if (resolved_cache) *resolved_cache = r;
    return e + r;
}

std::optional<std::string> Catalog::scalar(const std::string& family,
                                           const std::string& id,
                                           const std::string& field) const {
    if (field_read_log_) field_read_log_->emplace(family, field);
    const auto& children = resolved(family, id);
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        if (it->name != field) continue;
        if (const std::string* v = it->attr("value")) return expand_id(*v, id);
        if (const std::string* l = it->attr("Link")) return expand_id(*l, id);
        return std::string{};
    }
    return std::nullopt;
}

std::optional<double> Catalog::scalar_num(const std::string& family,
                                          const std::string& id,
                                          const std::string& field) const {
    auto s = scalar(family, id, field);
    if (!s || s->empty()) return std::nullopt;
    return std::strtod(s->c_str(), nullptr);
}

std::vector<std::string> Catalog::array_links(const std::string& family,
                                              const std::string& id,
                                              const std::string& field) const {
    std::vector<TwoSlot> slots = resolve_array_slots(family, id, field);
    std::vector<std::string> out;
    for (const TwoSlot& s : slots)
        if (s.present && !s.dead && !s.link.empty()) out.push_back(s.link);
    return out;
}

std::string Catalog::family_of(const std::string& tag) {
    if (tag.rfind("CRequirement", 0) == 0) return "CRequirement";
    if (tag.rfind("CUnit", 0) == 0) return "CUnit";
    if (tag.rfind("CWeapon", 0) == 0) return "CWeapon";
    if (tag.rfind("CEffect", 0) == 0) return "CEffect";
    if (tag.rfind("CAbil", 0) == 0) return "CAbil";
    if (tag.rfind("CBehavior", 0) == 0) return "CBehavior";
    if (tag.rfind("CUpgrade", 0) == 0) return "CUpgrade";
    if (tag.rfind("CValidator", 0) == 0) return "CValidator";
    if (tag.rfind("CMover", 0) == 0) return "CMover";
    if (tag.rfind("CFootprint", 0) == 0) return "CFootprint";
    if (tag.rfind("CButton", 0) == 0) return "CButton";
    if (tag.rfind("CTurret", 0) == 0) return "CTurret";
    if (tag.rfind("CTargetSort", 0) == 0) return "CTargetSort";
    static std::mutex lock;
    const std::lock_guard<std::mutex> hold(lock);
    if (tag.rfind("C", 0) == 0 &&
        std::find(unlisted_families_.begin(), unlisted_families_.end(), tag) ==
            unlisted_families_.end())
        unlisted_families_.push_back(tag);
    return tag;
}

const std::string* Catalog::const_value(const std::string& id) const {
    if (under_) return under_->const_value(id);
    auto it = consts_.find(id);
    return it == consts_.end() ? nullptr : &it->second;
}

const std::vector<core::XmlNode>& Catalog::singleton_fields(const std::string& family) const {
    if (under_) return under_->singleton_fields(family);
    static const std::vector<core::XmlNode> kEmpty;
    auto it = singletons_.find(family);
    return it == singletons_.end() ? kEmpty : it->second;
}

std::optional<std::string> Catalog::tag_default_scalar(const std::string& tag,
                                                       const std::string& field) const {
    if (under_) return under_->tag_default_scalar(tag, field);
    auto it = tag_defaults_.find(tag);
    if (it == tag_defaults_.end()) return std::nullopt;
    for (auto f = it->second.rbegin(); f != it->second.rend(); ++f) {
        if (f->name != field) continue;
        if (const std::string* v = f->attr("value")) return *v;
        return std::string{};
    }
    return std::nullopt;
}

std::vector<Catalog::TwoSlot> Catalog::resolve_array_slots(const std::string& family,
                                                           const std::string& id,
                                                           const std::string& field,
                                                           const std::string& expand_as) const {
    std::vector<TwoSlot> out;
    for (const NodeSlot& s : resolve_node_slots(family, id, field, expand_as)) {
        TwoSlot t;
        t.dead = s.dead;
        for (const SlotWrite& w : s.writes) {
            const std::string* lv = w.node->attr("Link");
            if (!lv) lv = w.node->attr("value");
            if (lv) {
                t.link = expand_id(*lv, w.self);
                t.present = true;
            }
        }
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<Catalog::NodeSlot> Catalog::resolve_node_slots(const std::string& family,
                                                           const std::string& id,
                                                           const std::string& field,
                                                           const std::string& expand_as) const {
    const std::string& self = expand_as.empty() ? id : expand_as;
    if (field_read_log_) field_read_log_->emplace(family, field);
    const Entry* e = find(family, id);
    if (!e) return {};

    std::vector<NodeSlot> base;
    static thread_local int parent_depth = 0;
    if (!e->parent.empty() && e->parent != id && parent_depth < 64) {
        ++parent_depth;
        try { base = ground().resolve_node_slots(family, e->parent, field, self); } catch (...) { --parent_depth; throw; }
        --parent_depth;
    }

    struct Own { long key; bool is_pos; std::vector<SlotWrite> writes; bool dead; };
    std::vector<Own> own;
    std::unordered_map<long, size_t> own_at;
    long counter = 0;
    long next_append = 0;
    long cur_decl = -1;
    std::vector<long> decl_index_keys;
    static const bool kPlainOverIndex = std::getenv("OMC_ARRAY_PLAIN_OVER_INDEX") != nullptr;
    for (size_t k = 0; k < e->own.size(); ++k) {
        if (e->own[k].name != field) {
            if (k < e->own_decl.size() && long(e->own_decl[k]) != cur_decl) {
                cur_decl = long(e->own_decl[k]); counter = next_append;
                decl_index_keys.clear();
            }
            continue;
        }
        if (k < e->own_decl.size() && long(e->own_decl[k]) != cur_decl) {
            cur_decl = long(e->own_decl[k]); counter = next_append;
            decl_index_keys.clear();
        }
        const XmlNode& c = e->own[k];
        int rm_state = -1;
        if (const std::string* rm = c.attr("removed"))
            rm_state = (*rm != "0" && !rm->empty()) ? 1 : 0;
        bool has_index = false; long index = 0;
        if (const std::string* ix = c.attr("index")) {
            char* end = nullptr; long n = std::strtol(ix->c_str(), &end, 10);
            if (end != ix->c_str() && *end == '\0') { has_index = true; index = n; }
        }
        long key;
        bool is_pos;
        if (has_index) { key = index; is_pos = false; decl_index_keys.push_back(index); }
        else {
            if (!kPlainOverIndex)
                while (std::find(decl_index_keys.begin(), decl_index_keys.end(), counter) != decl_index_keys.end()) ++counter;
            key = counter; is_pos = true; ++counter;
        }
        if (key + 1 > next_append) next_append = key + 1;
        auto it = own_at.find(key);
        if (it == own_at.end()) {
            own_at[key] = own.size();
            own.push_back(Own{key, is_pos, {SlotWrite{&c, self}}, rm_state == 1});
        } else {
            Own& o = own[it->second];
            o.writes.push_back(SlotWrite{&c, self});
            if (rm_state == 1) o.dead = true;
            else if (rm_state == 0) o.dead = false;
        }
    }

    static const bool kReviveOld = std::getenv("OMC_ARRAY_REVIVE_OLD") != nullptr;
    const size_t inherited = base.size();
    for (Own& o : own) {
        if (o.is_pos) {
            base.push_back(NodeSlot{std::move(o.writes), o.dead});
        } else {
            size_t idx = size_t(o.key < 0 ? 0 : o.key);
            if (idx > 65535) continue;
            if (idx >= base.size()) base.resize(idx + 1);
            NodeSlot& s = base[idx];
            s.writes.insert(s.writes.end(), o.writes.begin(), o.writes.end());
            if (o.dead) s.dead = true;
            else if (!kReviveOld && s.dead && idx < inherited)
                for (const SlotWrite& w : o.writes) {
                    const std::string* lv = w.node->attr("Link");
                    if (!lv) lv = w.node->attr("value");
                    if (lv && !lv->empty()) { s.dead = false; break; }
                }
        }
    }
    return base;
}

const core::XmlNodeList& Catalog::resolve_chain(const std::string& family, const std::string& id) const {
    if (under_) {
        const auto own = families_.find(family);
        if (own == families_.end() || !own->second.count(id)) return under_->resolve_chain(family, id);
    }
    std::unique_lock<std::recursive_mutex> hold(share_mutex(), std::defer_lock);
    if (g_catalog_shares.load(std::memory_order_acquire) > 0) hold.lock();
    std::string key = family + "\x1f" + id;
    auto cit = resolved_cache_.find(key);
    if (cit != resolved_cache_.end()) return cit->second;
    static const bool kCopies = std::getenv("OMC_CATALOG_RESOLVED_COPIES") != nullptr;

    core::XmlNodeList out;
    std::vector<XmlNode> copies;
    const Entry* e = find(family, id);
    if (e) {
        resolved_cache_.emplace(key, core::XmlNodeList{});
        if (!e->parent.empty() && e->parent != id) {
            const std::string& pf = find(family, e->parent) ? family : sibling_actor_family(family, e->parent);
            const auto& base = ground().resolve_chain(pf, e->parent);
            if (kCopies) for (const XmlNode& n : base) copies.push_back(n);
            else out.append(base);
        }
        if (kCopies) copies.insert(copies.end(), e->own.begin(), e->own.end());
        else for (const XmlNode& n : e->own) out.push_back(&n);
    }
    if (kCopies) {
        std::vector<XmlNode>& held = resolved_copies_[key] = std::move(copies);
        for (const XmlNode& n : held) out.push_back(&n);
    }
    return resolved_cache_[key] = std::move(out);
}

std::string Catalog::sibling_actor_family(const std::string& family, const std::string& id) const {
    if (family.rfind("CActor", 0) != 0) return family;
    if (under_) return under_->sibling_actor_family(family, id);
    const std::string* best = nullptr;
    for (const auto& [name, ids] : families_)
        if (name != family && name.rfind("CActor", 0) == 0 && ids.count(id) && (!best || name < *best)) best = &name;
    return best ? *best : family;
}

std::string Catalog::expand_id(std::string v, const std::string& id) {
    for (size_t p; (p = v.find("##id##")) != std::string::npos;)
        v.replace(p, 6, id);
    return v;
}

}

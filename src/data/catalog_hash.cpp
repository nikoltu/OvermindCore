#include "omc/data/catalog_hash.hpp"

#include <algorithm>
#include <utility>

#include "omc/data/catalog.hpp"

namespace omc::data {

namespace {

struct Fnv {
    uint64_t h = 0xcbf29ce484222325ull;
    void byte(uint8_t b) {
        h ^= b;
        h *= 0x100000001b3ull;
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i)));
    }
    void str(const std::string& s) {
        u32(uint32_t(s.size()));
        for (unsigned char c : s) byte(c);
    }
};

void hash_node(Fnv& f, const core::XmlNode& n) {
    f.str(n.name);
    std::vector<std::pair<std::string, std::string>> attrs = n.attrs;
    std::sort(attrs.begin(), attrs.end());
    f.u32(uint32_t(attrs.size()));
    for (const auto& [k, v] : attrs) {
        f.str(k);
        f.str(v);
    }
    f.str(n.text);
    f.u32(uint32_t(n.children.size()));
    for (const core::XmlNode& c : n.children) hash_node(f, c);
}

}

const std::vector<std::string>& sim_data_families() {
    static const std::vector<std::string> kFamilies = {
        "CAbil",    "CBehavior", "CEffect",      "CFootprint", "CMover",  "CRequirement",
        "CTargetSort", "CTurret", "CUnit",       "CUpgrade",   "CValidator", "CWeapon"};
    return kFamilies;
}

uint64_t sim_data_hash(const Catalog& catalog) {
    Fnv f;
    f.str("omc-sim-data-1");
    for (const std::string& family : sim_data_families()) {
        std::vector<std::string> ids = catalog.ids(family);
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        f.str(family);
        f.u32(uint32_t(ids.size()));
        for (const std::string& id : ids) {
            const Catalog::Entry* e = catalog.find(family, id);
            if (!e) continue;
            f.str(e->tag);
            f.str(e->id);
            f.str(e->parent);
            f.byte(e->is_default ? 1 : 0);
            std::vector<std::pair<std::string, std::string>> attrs = e->attrs;
            std::sort(attrs.begin(), attrs.end());
            f.u32(uint32_t(attrs.size()));
            for (const auto& [k, v] : attrs) {
                f.str(k);
                f.str(v);
            }
            f.u32(uint32_t(e->own.size()));
            for (const core::XmlNode& n : e->own) hash_node(f, n);
        }
    }
    std::vector<std::pair<std::string, std::string>> consts(catalog.consts().begin(), catalog.consts().end());
    std::sort(consts.begin(), consts.end());
    f.u32(uint32_t(consts.size()));
    for (const auto& [k, v] : consts) {
        f.str(k);
        f.str(v);
    }
    return f.h;
}

}

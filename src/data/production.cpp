#include "omc/data/production.hpp"
#include "omc/data/catalog.hpp"

#include <cstdlib>

namespace omc::data {

void Production::build(const Catalog& cat) {
    edges_.clear();
    by_ability_.clear();
    by_product_.clear();

    for (const std::string& id : cat.ids("CAbil")) {
        const Catalog::Entry* e = cat.find("CAbil", id);
        if (!e) continue;
        const std::string& tag = e->tag;
        if (tag != "CAbilBuild" && tag != "CAbilTrain" && tag != "CAbilWarpTrain" &&
            tag != "CAbilMorph" && tag != "CAbilMerge" && !cat.calldown_magazine(id))
            continue;

        for (const Catalog::AbilInfoRow& r : cat.ability_info_rows(id)) {
            if (r.self_macro || r.unit.empty()) continue;
            const ProductInfo pi{id,           r.index,      r.unit,
                                 cat.button_requirement(id, r.index),
                                 r.time,       r.unit_count, r.warp_charge, tag == "CAbilMorph"};
            edges_.push_back(pi);
            by_ability_[id].push_back(pi);
            by_product_[pi.product].push_back(pi);
        }
    }
}

void Production::follow_forms(const Catalog& cat) {
    reached_.clear();
    std::vector<std::string> open;
    const auto reach = [&](const std::string& type) {
        if (!type.empty() && reached_.insert(type).second) open.push_back(type);
    };
    for (const ProductInfo& e : edges_)
        if (!e.from_morph) reach(e.product);
    while (!open.empty()) {
        const std::string type = open.back();
        open.pop_back();
        for (const std::string& form : cat.next_forms(type)) reach(form);
    }
}

static const std::vector<ProductInfo> kEmpty;

const std::vector<ProductInfo>& Production::products_of(
    const std::string& ability) const {
    auto it = by_ability_.find(ability);
    return it == by_ability_.end() ? kEmpty : it->second;
}

const std::vector<ProductInfo>& Production::producers_of(
    const std::string& product) const {
    auto it = by_product_.find(product);
    return it == by_product_.end() ? kEmpty : it->second;
}

bool Production::can_produce(const Catalog& cat, const std::string& ability,
                            const std::string& product,
                            const TechState& st) const {
    auto it = by_ability_.find(ability);
    if (it == by_ability_.end()) return false;
    for (const ProductInfo& pi : it->second) {
        if (pi.product != product) continue;
        const std::string needs = cat.layered_on() ? cat.button_requirement(ability, pi.index) : pi.requirement;
        if (needs.empty()) return true;
        return eval_requirement(cat, needs, "Use", st);
    }
    if (cat.layered_on())
        for (const Catalog::AbilInfoRow& r : cat.ability_info_rows(ability)) {
            if (r.unit != product || r.self_macro) continue;
            const std::string needs = cat.button_requirement(ability, r.index);
            return needs.empty() || eval_requirement(cat, needs, "Use", st);
        }
    return false;
}

}

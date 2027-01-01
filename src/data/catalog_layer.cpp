#include <cstdlib>
#include <utility>

#include "omc/data/catalog.hpp"

namespace omc::data {

namespace {

struct PathStep {
    std::string name, index;
    bool indexed = false;
};

std::vector<PathStep> path_steps(const std::string& path) {
    std::vector<PathStep> out;
    for (std::size_t at = 0; at <= path.size();) {
        const std::size_t end = std::min(path.find('.', at), path.size());
        const std::string part = path.substr(at, end - at);
        const std::size_t open = part.find('[');
        PathStep step;
        step.name = part.substr(0, open);
        if (open != std::string::npos) {
            step.indexed = true;
            step.index = part.substr(open + 1, part.find(']', open) - open - 1);
        }
        if (step.name.empty()) return {};
        out.push_back(std::move(step));
        at = end + 1;
    }
    return out;
}

core::XmlNode path_node(const std::vector<PathStep>& steps, std::size_t at, const std::string& value) {
    core::XmlNode node;
    node.name = steps[at].name;
    if (steps[at].indexed) node.attrs.emplace_back("index", steps[at].index);
    if (at + 1 == steps.size()) {
        node.attrs.emplace_back("value", value);
        return node;
    }
    if (at + 2 == steps.size() && !steps[at + 1].indexed) node.attrs.emplace_back(steps[at + 1].name, value);
    node.children.push_back(path_node(steps, at + 1, value));
    return node;
}

}

std::unique_ptr<Catalog> Catalog::layer_over(const Catalog& base) {
    auto out = std::make_unique<Catalog>();
    out->under_ = &base.ground();
    out->hotkey_suffix_ = base.hotkey_suffix_;
    out->hotkey_grid_ = base.hotkey_grid_;
    out->mission_roots_ = base.mission_roots_;
    return out;
}

void Catalog::write_over(const std::string& family, const std::string& id, const std::string& path, const std::string& value) {
    const std::vector<PathStep> steps = path_steps(path);
    const Entry* was = find(family, id);
    if (!under_ || !was || steps.empty()) return;
    Entry& mine = families_[family].emplace(id, *was).first->second;
    mine.own.push_back(path_node(steps, 0, value));
    mine.own_decl.push_back(mine.decl_seen++);
    resolved_cache_.clear();
    resolved_copies_.clear();
    forget_derived();
}

std::string Catalog::value_at(const std::string& family, const std::string& id, const std::string& path) const {
    const std::vector<PathStep> steps = path_steps(path);
    std::vector<const core::XmlNode*> at;
    for (const core::XmlNode& n : resolved(family, id)) at.push_back(&n);
    std::string out;
    for (std::size_t k = 0; k < steps.size(); ++k) {
        std::vector<const core::XmlNode*> next;
        std::size_t place = 0;
        for (const core::XmlNode* n : at) {
            if (n->name != steps[k].name) continue;
            const std::string index = n->attr_or("index", std::to_string(place++));
            if (!steps[k].indexed || index == steps[k].index) next.push_back(n);
        }
        const bool last = k + 1 == steps.size();
        for (const core::XmlNode* n : next) {
            if (last) out = n->attr_or("value", out);
            else if (k + 2 == steps.size()) out = n->attr_or(steps[k + 1].name.c_str(), out);
        }
        at.clear();
        for (const core::XmlNode* n : next)
            for (const core::XmlNode& c : n->children) at.push_back(&c);
    }
    return out;
}

std::optional<std::string> Catalog::written_text(const std::string& button_id, const std::string& field) const {
    if (!under_) return std::nullopt;
    const auto family = families_.find("CButton");
    if (family == families_.end() || !family->second.count(button_id)) return std::nullopt;
    const auto now = scalar("CButton", button_id, field);
    if (!now || now == under_->scalar("CButton", button_id, field)) return std::nullopt;
    const std::string* text = strings().find(*now);
    return text ? *text : *now;
}

}

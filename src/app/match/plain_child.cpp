#include "omc/app/plain_child.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::app {

std::shared_ptr<const data::SiteOps> plain_child_ops(const data::Catalog& cat, const std::string& actor, const std::vector<render::ActorEventRule>& rules, bool has_clip) {
    static const bool old = std::getenv("OMC_PLAIN_CHILD_OLD") != nullptr;
    if (old || !cat.find("CActorModel", actor)) return nullptr;
    if (std::any_of(rules.begin(), rules.end(), [](const render::ActorEventRule& r) { return r.head == "UnitConstruction"; })) return nullptr;
    data::SiteOps ops = data::read_site_ops(cat, "CActorModel", actor);
    const bool shifted = std::any_of(ops.list.begin(), ops.list.end(), [](const data::SiteOp& op) { return op.kind == data::SiteOpKind::Offset; });
    return has_clip && !shifted ? nullptr : std::make_shared<const data::SiteOps>(std::move(ops));
}

}

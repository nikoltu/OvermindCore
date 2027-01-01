#pragma once

#include <memory>
#include <string>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/data/site_ops.hpp"
#include "omc/render/actor.hpp"

namespace omc::app {

std::shared_ptr<const data::SiteOps> plain_child_ops(const data::Catalog& cat, const std::string& actor, const std::vector<render::ActorEventRule>& rules, bool has_clip);

}

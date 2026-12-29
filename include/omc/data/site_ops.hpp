#pragma once

#include <string>
#include <vector>

#include "omc/data/attach_query.hpp"

namespace omc::data {

class Catalog;

enum class SiteOpKind { Attach, TargetPoint, ScopePosition, ScopeBearings, Offset, Turn, Flat, Face, Up, Ground, Tip, Smooth, Unread };

struct SiteOp {
    SiteOpKind kind = SiteOpKind::Unread;
    std::string id;
    AttachQuery query;
    std::string point;
    float v[3] = {0.0f, 0.0f, 0.0f};
    float up[3] = {0.0f, 0.0f, 1.0f};
    bool local = false;
    bool height_only = false;
    bool not_below_host = false;
    bool hold_position = false;
    bool hold_rotation = false;
    float speed_up = 0.0f;
    float slow_down = 0.0f;
    float fastest = 0.0f;
};

struct SiteOps {
    std::vector<SiteOp> list;
    bool hold_position = false;
    bool hold_rotation = false;
    const SiteOp* attach() const;
    bool holds() const;
};

struct Inherits {
    bool visibility = false;
    bool tint = false;
    bool opacity = false;
    bool team = false;
    bool once = false;
    bool any() const { return visibility || tint || opacity || team; }
};

Inherits read_inherits(const Catalog& catalog, const std::string& family, const std::string& actor);
SiteOp read_site_op(const Catalog& catalog, const std::string& id);
SiteOps read_site_ops(const Catalog& catalog, const std::string& family, const std::string& actor);
SiteOps attach_site(const std::string& point);

}

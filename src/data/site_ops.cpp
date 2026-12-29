#include "omc/data/site_ops.hpp"

#include <cstdio>
#include <sstream>

#include "omc/data/catalog.hpp"

namespace omc::data {

namespace {

bool names_value(const core::XmlNodeList& fields, const char* value) {
    for (const core::XmlNode& n : fields)
        for (const auto& a : n.attrs)
            if (a.second == value) return true;
    return false;
}

bool flag(const core::XmlNodeList& fields, const char* name) {
    bool on = false;
    for (const core::XmlNode& n : fields)
        if (n.name == name || n.attr_or("index", "") == name) on = n.attr_or("value", "0") == "1";
    return on;
}

bool read_vector(const Catalog& cat, const std::string& family, const std::string& id, const char* field, float out[3]) {
    const std::string v = cat.scalar(family, id, field).value_or("");
    float got[3];
    if (std::sscanf(v.c_str(), "%f,%f,%f", &got[0], &got[1], &got[2]) != 3) return false;
    for (int k = 0; k < 3; ++k) out[k] = got[k];
    return true;
}

void read_attach(const Catalog& cat, SiteOp& op) {
    for (const core::XmlNode& n : cat.resolved("CActorSiteOpAttach", op.id)) {
        if (n.name != "AttachQuery") continue;
        std::string methods = n.attr_or("Methods", "");
        if (!methods.empty() && methods[0] == '$')
            if (const std::string* v = cat.const_value(methods)) methods = *v;
        op.query = read_attach_query(methods, n.attr_or("Fallback", ""));
    }
    for (const AttachMethod& m : op.query.chain)
        if (op.point.empty() && m.kind == AttachMethodKind::Filter) op.point = m.keys.front();
    if (op.point.empty()) op.point = op.query.fallback;
    if (!op.point.empty() && op.point.rfind("Ref_", 0) != 0) op.point = "Ref_" + op.point;
    if (!op.query.empty()) op.kind = SiteOpKind::Attach;
}

struct OpFamily {
    const char* family;
    void (*read)(const Catalog& cat, const char* family, SiteOp& op);
};

const OpFamily kFamilies[] = {
    {"CActorSiteOpAttach", [](const Catalog& cat, const char*, SiteOp& op) { read_attach(cat, op); }},
    {"CActorSiteOpEffect", [](const Catalog& cat, const char* family, SiteOp& op) {
        const core::XmlNodeList& fields = cat.resolved(family, op.id);
        if (names_value(fields, "TargetPoint")) op.kind = SiteOpKind::TargetPoint;
        op.height_only = flag(fields, "ZOnly");
    }},
    {"CActorSiteOpBasic", [](const Catalog& cat, const char* family, SiteOp& op) {
        const core::XmlNodeList& fields = cat.resolved(family, op.id);
        if (names_value(fields, "ScopePosition")) op.kind = SiteOpKind::ScopePosition;
        else if (names_value(fields, "ScopeBearings")) op.kind = SiteOpKind::ScopeBearings;
    }},
    {"CActorSiteOpLocalOffset", [](const Catalog& cat, const char* family, SiteOp& op) {
        if (read_vector(cat, family, op.id, "LocalOffset", op.v)) op.kind = SiteOpKind::Offset;
    }},
    {"CActorSiteOpRotationExplicit", [](const Catalog& cat, const char* family, SiteOp& op) {
        if (read_vector(cat, family, op.id, "Forward", op.v)) op.kind = SiteOpKind::Turn;
        read_vector(cat, family, op.id, "Up", op.up);
        op.local = flag(cat.resolved(family, op.id), "IsLocal");
    }},
    {"CActorSiteOpForward", [](const Catalog& cat, const char* family, SiteOp& op) {
        if (read_vector(cat, family, op.id, "Forward", op.v)) op.kind = SiteOpKind::Face;
    }},
    {"CActorSiteOpUp", [](const Catalog& cat, const char* family, SiteOp& op) {
        if (read_vector(cat, family, op.id, "Up", op.up)) op.kind = SiteOpKind::Up;
    }},
    {"CActorSiteOp2DRotation", [](const Catalog&, const char*, SiteOp& op) { op.kind = SiteOpKind::Flat; }},
    {"CActorSiteOpShadow", [](const Catalog&, const char*, SiteOp& op) { op.kind = SiteOpKind::Ground; }},
    {"CActorSiteOpTipability", [](const Catalog& cat, const char* family, SiteOp& op) {
        op.kind = SiteOpKind::Tip;
        op.not_below_host = flag(cat.resolved(family, op.id), "NoLowerThanScope");
    }},
    {"CActorSiteOpRotationSmooth", [](const Catalog&, const char*, SiteOp& op) {
        if (op.id != "SOpRotationSmooth") return;
        op.kind = SiteOpKind::Smooth;
        op.speed_up = op.slow_down = 900.0f;
        op.fastest = 225.0f;
    }},
};

}

const SiteOp* SiteOps::attach() const {
    for (const SiteOp& op : list)
        if (op.kind == SiteOpKind::Attach) return &op;
    return nullptr;
}

bool SiteOps::holds() const {
    if (hold_position || hold_rotation) return true;
    for (const SiteOp& op : list)
        if (op.hold_position || op.hold_rotation) return true;
    return false;
}

SiteOp read_site_op(const Catalog& cat, const std::string& id) {
    SiteOp op;
    op.id = id;
    for (const OpFamily& f : kFamilies) {
        if (!cat.find(f.family, id)) continue;
        f.read(cat, f.family, op);
        op.hold_position = flag(cat.resolved(f.family, id), "HoldPosition");
        op.hold_rotation = flag(cat.resolved(f.family, id), "HoldRotation");
        break;
    }
    return op;
}

SiteOps read_site_ops(const Catalog& cat, const std::string& family, const std::string& actor) {
    SiteOps out;
    std::string ops;
    for (const core::XmlNode& n : cat.resolved(family, actor))
        if (n.name == "HostSiteOps") {
            if (const std::string* v = n.attr("Ops")) ops = *v;
            if (const std::string* v = n.attr("HoldPosition")) out.hold_position = *v == "1";
            if (const std::string* v = n.attr("HoldRotation")) out.hold_rotation = *v == "1";
        }
    std::istringstream words(ops);
    std::string id;
    while (words >> id) out.list.push_back(read_site_op(cat, id));
    return out;
}

Inherits read_inherits(const Catalog& cat, const std::string& family, const std::string& actor) {
    Inherits in;
    const core::XmlNodeList& fields = cat.resolved(family, actor);
    const auto set = [&](const char* key) {
        bool on = false;
        for (const core::XmlNode& n : fields)
            if (n.name == "Inherits" && n.attr_or("index", "") == key) on = n.attr_or("value", "0") == "1";
        return on;
    };
    in.visibility = set("Visibility");
    in.tint = set("TintColor");
    in.opacity = set("Opacity");
    in.team = set("TeamColor");
    in.once = cat.scalar(family, actor, "InheritType").value_or("") == "OneShot";
    return in;
}

SiteOps attach_site(const std::string& point) {
    SiteOps out;
    SiteOp op;
    op.kind = SiteOpKind::Attach;
    op.query = read_attach_query(point, "");
    op.point = point;
    out.list.push_back(std::move(op));
    return out;
}

}

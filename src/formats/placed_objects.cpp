#include "omc/formats/placed_objects.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/xml.hpp"

namespace omc::formats {

PlacedObjects parse_placed_objects(const std::vector<std::uint8_t>& objects_xml) {
    PlacedObjects out;
    core::XmlNode root = core::xml_parse(objects_xml);

    const core::XmlNode* po = root.name == "PlacedObjects" ? &root : nullptr;
    if (!po)
        for (const auto& c : root.children)
            if (c.name == "PlacedObjects") { po = &c; break; }
    if (!po) po = &root;

    if (const std::string* v = po->attr("Version")) out.version = std::atoi(v->c_str());

    for (const core::XmlNode* u : po->elements("ObjectUnit")) {
        PlacedUnit pu;
        pu.unit_type = u->attr_or("UnitType", "");
        detail::parse_vec3(u->attr_or("Position", ""), pu.x, pu.y, pu.z);
        pu.rotation = std::strtof(u->attr_or("Rotation", "0").c_str(), nullptr);
        pu.player = std::atoi(u->attr_or("Player", "0").c_str());
        if (const std::string* v = u->attr("Variation")) pu.variation = std::atoi(v->c_str());
        pu.id = std::atoi(u->attr_or("Id", "0").c_str());
        if (const std::string* v = u->attr("Resources")) pu.resources = std::atoi(v->c_str());
        pu.resources_at[0] = pu.resources;
        const auto level_of = [](const core::XmlNode& at) { return std::size_t(std::clamp(std::atoi(at.attr_or("Index", "0").c_str()), 0, 4)); };
        for (const core::XmlNode* at : u->elements("Resources"))
            if (const std::size_t level = level_of(*at)) pu.resources_at[level] = std::atoi(at->attr_or("Value", "-1").c_str());
        for (const core::XmlNode* at : u->elements("AIActive"))
            if (const std::size_t level = level_of(*at)) pu.absent_at[level] = at->attr_or("Value", "1") == "0";
        for (const core::XmlNode* at : u->elements("AIRebuild"))
            if (const std::string* v = at->attr("Value")) pu.rebuild_at[level_of(*at)] = std::atoi(v->c_str());
        pu.rebuild = pu.rebuild_at[0];
        for (const core::XmlNode* f : u->elements("AIFlag"))
            if (f->attr_or("Index", "") == "IsUseable") pu.static_guard = f->attr_or("Value", "1") == "0";
        for (const core::XmlNode* f : u->elements("Flag")) {
            const bool on = f->attr_or("Value", "") != "0";
            if (f->attr_or("Index", "") == "UnitNoCreate") pu.no_create = on;
            if (f->attr_or("Index", "") == "UnitHidden") pu.hidden = on;
        }
        for (const core::XmlNode* t : u->elements("Texture")) {
            if (t->attr_or("TexSlot", "") == "main") pu.look = t->attr_or("TexProps", "");
            if (const std::string link = t->attr_or("TexLink", ""); !link.empty()) pu.decal = link;
        }
        out.units.push_back(std::move(pu));
    }
    for (const core::XmlNode* d : po->elements("ObjectDoodad")) {
        PlacedDoodad pd;
        pd.type = d->attr_or("Type", "");
        pd.id = std::atoi(d->attr_or("Id", "0").c_str());
        detail::parse_vec3(d->attr_or("Position", ""), pd.x, pd.y, pd.z);
        pd.rotation = std::strtof(d->attr_or("Rotation", "0").c_str(), nullptr);
        pd.pitch = std::strtof(d->attr_or("Pitch", "0").c_str(), nullptr);
        pd.roll = std::strtof(d->attr_or("Roll", "0").c_str(), nullptr);
        detail::parse_vec3_or(d->attr_or("Scale", ""), pd.sx, pd.sy, pd.sz, 1.0f);
        pd.variation = std::atoi(d->attr_or("Variation", "0").c_str());
        if (const std::string* tc = d->attr("TintColor")) {
            float r = 255.0f, g = 255.0f, b = 255.0f;
            detail::parse_vec3_or(*tc, r, g, b, 255.0f);
            const std::size_t sp = tc->find(' ');
            pd.has_tint = true;
            pd.tint[0] = r / 255.0f; pd.tint[1] = g / 255.0f; pd.tint[2] = b / 255.0f;
            pd.tint_mult = sp != std::string::npos ? std::strtof(tc->c_str() + sp + 1, nullptr) : 1.0f;
        }
        for (const core::XmlNode* f : d->elements("Flag"))
        {
            if (f->attr_or("Index", "") == "NoDoodadFootprint" && f->attr_or("Value", "") != "0")
                pd.no_footprint = true;
            if (f->attr_or("Index", "") == "HeightAbsolute" && f->attr_or("Value", "") != "0")
                pd.height_absolute = true;
        }
        out.doodads.push_back(std::move(pd));
    }
    for (const core::XmlNode* pt : po->elements("ObjectPoint")) {
        PlacedPoint pp;
        pp.type = pt->attr_or("Type", "");
        pp.name = pt->attr_or("Name", "");
        detail::parse_vec3(pt->attr_or("Position", ""), pp.x, pp.y, pp.z);
        pp.rotation = std::strtof(pt->attr_or("Rotation", "0").c_str(), nullptr);
        pp.id = std::atoi(pt->attr_or("Id", "0").c_str());
        if (pp.type == "NoFlyZone") pp.no_fly = std::strtof(pt->attr_or("PathingRadiusHard", "0").c_str(), nullptr);
        if (pp.type == "StartLoc") out.start_locations.emplace_back(pp.x, pp.y);
        out.points.push_back(std::move(pp));
    }
    for (const core::XmlNode* c : po->elements("ObjectCamera")) {
        PlacedCamera pc;
        pc.id = std::atoi(c->attr_or("Id", "0").c_str());
        pc.name = c->attr_or("Name", "");
        detail::parse_vec3(c->attr_or("Position", ""), pc.x, pc.y, pc.z);
        float tz = 0;
        detail::parse_vec3_or(c->attr_or("CameraTarget", ""), pc.target_x, pc.target_y, tz, 0.0f);
        if (!c->attr("CameraTarget")) {
            pc.target_x = pc.x;
            pc.target_y = pc.y;
        }
        pc.rotation = std::strtof(c->attr_or("Rotation", "0").c_str(), nullptr);
        for (const core::XmlNode* v : c->elements("CameraValue"))
            pc.values.emplace_back(v->attr_or("Index", ""), std::strtof(v->attr_or("Value", "0").c_str(), nullptr));
        if (!pc.values.empty() && pc.z != 0.0f) pc.values.emplace_back(kCameraPlacedZ, pc.z);
        if (!pc.values.empty() && tz != 0.0f) pc.values.emplace_back(kCameraTargetZ, tz);
        for (const core::XmlNode* f : c->elements("Flag"))
            if (f->attr_or("Index", "") == kCameraHeightAbsolute && f->attr_or("Value", "") != "0") pc.values.emplace_back(kCameraHeightAbsolute, 1.0f);
        out.cameras.push_back(std::move(pc));
    }
    return out;
}

void settle_level(PlacedObjects& objects, int level) {
    const std::size_t at = std::size_t(std::clamp(level, 1, 4));
    for (PlacedUnit& pu : objects.units) {
        pu.absent = pu.absent_at[at];
        pu.resources = pu.resources_at[at] >= 0 ? pu.resources_at[at] : pu.resources_at[0];
        pu.rebuild = pu.rebuild_at[at] >= 0 ? pu.rebuild_at[at] : pu.rebuild_at[0];
    }
}

}

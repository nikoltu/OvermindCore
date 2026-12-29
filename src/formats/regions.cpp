#include "omc/formats/regions.hpp"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/xml.hpp"

namespace omc::formats {

std::vector<MapRegion> parse_regions(const std::vector<std::uint8_t>& xml) {
    std::vector<MapRegion> out;
    core::XmlNode root = core::xml_parse(xml);
    const core::XmlNode* rs = root.name == "Regions" ? &root : nullptr;
    if (!rs)
        for (const auto& c : root.children)
            if (c.name == "Regions") { rs = &c; break; }
    if (!rs) return out;
    for (const core::XmlNode* r : rs->elements("region")) {
        MapRegion mr;
        mr.id = std::atoi(r->attr_or("id", "0").c_str());
        for (const core::XmlNode* n : r->elements("name")) mr.name = n->attr_or("value", "");
        for (const core::XmlNode* s : r->elements("shape")) {
            RegionShape sh;
            const std::string type = s->attr_or("type", "");
            sh.negative = s->attr_or("negative", "0") == "1";
            for (const core::XmlNode* f : s->elements("negative")) sh.negative = f->attr_or("value", "0") == "1";
            if (type == "circle") {
                sh.kind = RegionShape::Kind::Circle;
                for (const core::XmlNode* c : s->elements("center")) {
                    float v[2] = {0, 0};
                    detail::parse_floats(c->attr_or("value", ""), v, 2);
                    sh.cx = v[0];
                    sh.cy = v[1];
                }
                for (const core::XmlNode* c : s->elements("radius"))
                    sh.radius = std::strtof(c->attr_or("value", "0").c_str(), nullptr);
            } else if (type == "rect" || type == "diamond") {
                sh.kind = type == "rect" ? RegionShape::Kind::Rect : RegionShape::Kind::Diamond;
                for (const core::XmlNode* q : s->elements("quad")) {
                    float v[4] = {0, 0, 0, 0};
                    detail::parse_floats(q->attr_or("value", ""), v, 4);
                    sh.x0 = v[0] < v[2] ? v[0] : v[2];
                    sh.x1 = v[0] < v[2] ? v[2] : v[0];
                    sh.y0 = v[1] < v[3] ? v[1] : v[3];
                    sh.y1 = v[1] < v[3] ? v[3] : v[1];
                }
            } else {
                continue;
            }
            mr.shapes.push_back(sh);
        }
        out.push_back(std::move(mr));
    }
    return out;
}

}

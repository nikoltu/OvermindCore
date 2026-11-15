#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/core/xml.hpp"

namespace omc::formats {

struct RegionShape {
    enum class Kind : std::uint8_t { Circle, Rect, Diamond } kind = Kind::Circle;
    bool negative = false;
    float cx = 0, cy = 0, radius = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

struct MapRegion {
    int id = 0;
    std::string name;
    std::vector<RegionShape> shapes;

    bool contains(float x, float y) const {
        bool in = false;
        for (const RegionShape& s : shapes) {
            bool hit = false;
            switch (s.kind) {
                case RegionShape::Kind::Circle: {
                    const float dx = x - s.cx, dy = y - s.cy;
                    hit = dx * dx + dy * dy <= s.radius * s.radius;
                    break;
                }
                case RegionShape::Kind::Rect: hit = x >= s.x0 && x <= s.x1 && y >= s.y0 && y <= s.y1; break;
                case RegionShape::Kind::Diamond: {
                    const float hw = (s.x1 - s.x0) * 0.5f, hh = (s.y1 - s.y0) * 0.5f;
                    if (hw > 0 && hh > 0) {
                        const float dx = x - (s.x0 + hw), dy = y - (s.y0 + hh);
                        hit = (dx < 0 ? -dx : dx) / hw + (dy < 0 ? -dy : dy) / hh <= 1.0f;
                    }
                    break;
                }
            }
            if (!hit) continue;
            in = !s.negative;
        }
        return in;
    }

    bool bounds(float& x0, float& y0, float& x1, float& y1) const {
        bool any = false;
        for (const RegionShape& s : shapes) {
            if (s.negative) continue;
            float a, b, c, d;
            if (s.kind == RegionShape::Kind::Circle) {
                a = s.cx - s.radius; b = s.cy - s.radius; c = s.cx + s.radius; d = s.cy + s.radius;
            } else {
                a = s.x0; b = s.y0; c = s.x1; d = s.y1;
            }
            if (!any) { x0 = a; y0 = b; x1 = c; y1 = d; any = true; continue; }
            if (a < x0) x0 = a;
            if (b < y0) y0 = b;
            if (c > x1) x1 = c;
            if (d > y1) y1 = d;
        }
        return any;
    }
};

namespace detail {
inline void parse_floats(const std::string& s, float* out, int n) {
    const char* p = s.c_str();
    for (int i = 0; i < n; ++i) {
        char* end = nullptr;
        out[i] = std::strtof(p, &end);
        if (!end || end == p) return;
        p = end;
        if (*p == ',') ++p;
    }
}
}

inline std::vector<MapRegion> parse_regions(const std::vector<std::uint8_t>& xml) {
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

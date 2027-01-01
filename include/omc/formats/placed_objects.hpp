#pragma once

#include <cstdint>
#include <cstdlib>
#include <array>
#include <string>
#include <vector>

namespace omc::formats {

struct PlacedUnit {
    std::string unit_type;
    float x = 0, y = 0, z = 0;
    float rotation = 0;
    int player = 0;
    int variation = -1;
    int id = 0;
    int resources = -1;
    std::array<int, 5> resources_at{-1, -1, -1, -1, -1};
    std::array<bool, 5> absent_at{};
    bool absent = false;
    std::array<int, 5> rebuild_at{-1, -1, -1, -1, -1};
    int rebuild = -1;
    bool static_guard = false;
    bool no_create = false;
    bool hidden = false;
    std::string look, decal;
};

struct PlacedDoodad {
    std::string type;
    int id = 0;
    float x = 0, y = 0, z = 0;
    float rotation = 0;
    float pitch = 0, roll = 0;
    float sx = 1, sy = 1, sz = 1;
    int variation = 0;
    bool no_footprint = false;
    bool height_absolute = false;
    bool has_tint = false;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    float tint_mult = 1.0f;
};

struct PlacedPoint {
    std::string type;
    std::string name;
    float x = 0, y = 0, z = 0;
    float rotation = 0;
    float no_fly = 0;
    int id = 0;
};

struct PlacedCamera {
    int id = 0;
    std::string name;
    float x = 0, y = 0, z = 0;
    float target_x = 0, target_y = 0;
    float rotation = 0;
    std::vector<std::pair<std::string, float>> values;
};

inline constexpr char kCameraHeightAbsolute[] = "HeightAbsolute";
inline constexpr char kCameraPlacedZ[] = "PlacedZ", kCameraTargetZ[] = "TargetZ";

struct PlacedObjects {
    int version = 0;
    std::vector<PlacedUnit> units;
    std::vector<PlacedDoodad> doodads;
    std::vector<PlacedPoint> points;
    std::vector<PlacedCamera> cameras;
    std::vector<std::pair<float, float>> start_locations;
};

namespace detail {
inline void parse_vec3_or(const std::string& s, float& x, float& y, float& z, float d) {
    x = y = z = d;
    if (s.empty()) return;
    const char* p = s.c_str();
    char* end = nullptr;
    x = std::strtof(p, &end);
    if (end && *end == ',') y = std::strtof(end + 1, &end);
    if (end && *end == ',') z = std::strtof(end + 1, &end);
}

inline void parse_vec3(const std::string& s, float& x, float& y, float& z) {
    x = y = z = 0.0f;
    const char* p = s.c_str();
    char* end = nullptr;
    x = std::strtof(p, &end);
    if (end && *end == ',') y = std::strtof(end + 1, &end);
    if (end && *end == ',') z = std::strtof(end + 1, &end);
}
}

PlacedObjects parse_placed_objects(const std::vector<std::uint8_t>& objects_xml);
void settle_level(PlacedObjects& objects, int level);

inline bool is_resource_type(const std::string& t) {
    auto has = [&](const char* s) { return t.find(s) != std::string::npos; };
    return has("Mineral") || has("Geyser") || has("Vespene");
}

}

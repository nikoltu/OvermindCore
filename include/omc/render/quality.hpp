#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace omc::render {

enum class ShadowQuality : std::uint8_t { Full = 0, Units = 1, Off = 2 };
enum class TerrainQuality : std::uint8_t { High = 0, Medium = 1, Low = 2 };
enum class DoodadDensity : std::uint8_t { All = 0, Medium = 1, Low = 2 };

struct RenderQuality {
    ShadowQuality shadows = ShadowQuality::Full;
    int scale_pct = 100;
    std::uint32_t shadow_dim = 2048;
    TerrainQuality terrain = TerrainQuality::High;
    DoodadDensity doodads = DoodadDensity::All;
    bool blob_shadows = false;
    std::uint8_t model_level = 2;
    std::uint8_t effects_level = 3;
    std::uint8_t shader_level = 3;
};

inline RenderQuality& render_quality() {
    static RenderQuality q;
    return q;
}

inline bool quality_terms_old() {
    static const bool k = std::getenv("OMC_QUALITY_TERMS_OLD") != nullptr;
    return k;
}

inline bool blob_shadow_old() {
    static const bool k = std::getenv("OMC_BLOB_SHADOW_OLD") != nullptr;
    return k;
}

inline int quality_term(const RenderQuality& q, const std::string& key, const std::string& value) {
    if (key == "ModelIsLowQuality") return q.model_level == 0 ? 1 : 0;
    if (key != "Option") return -1;
    const std::size_t sp = value.find(' ');
    if (sp == std::string::npos) return -1;
    const std::string group = value.substr(0, sp);
    const std::size_t b = value.find_first_not_of(' ', sp);
    const std::size_t e = value.find_last_not_of(' ');
    if (b == std::string::npos) return -1;
    const std::string level = value.substr(b, e - b + 1);
    static const char* const kNames[] = {"Low", "Medium", "High", "Ultra", "Extreme"};
    int idx = -1;
    for (int i = 0; i < 5; ++i)
        if (level == kNames[i]) idx = i;
    if (idx < 0) return -1;
    if (group == "Model") return idx <= 2 ? (q.model_level == idx ? 1 : 0) : -1;
    if (group == "Effects") return idx <= 3 ? (q.effects_level == idx ? 1 : 0) : -1;
    if (group == "Shader") return q.shader_level == idx ? 1 : 0;
    return -1;
}

inline std::uint32_t scaled_extent(std::uint32_t full, int pct) {
    const int p = std::clamp(pct, 25, 100);
    return std::max<std::uint32_t>(1, std::uint32_t((std::uint64_t(full) * std::uint64_t(p) + 50) / 100));
}

}

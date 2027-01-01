#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace omc::render {

enum class ShadowQuality : std::uint8_t { Full = 0, Units = 1, Off = 2 };
enum class TerrainQuality : std::uint8_t { High = 0, Medium = 1, Low = 2 };
enum class DoodadDensity : std::uint8_t { All = 0, Medium = 1, Low = 2 };
enum class PortraitView : std::uint8_t { Off = 0, Still = 1, Moving = 2 };

inline bool quality_switch(const char* name) { return std::getenv(name) != nullptr; }

inline bool ssao_place_old() {
    static const bool k = quality_switch("OMC_SSAO_PLACE_OLD");
    return k;
}

inline bool lighting_row_old() {
    static const bool k = quality_switch("OMC_LIGHTING_ROW_OLD");
    return k;
}

inline bool shader_row_old() {
    static const bool k = quality_switch("OMC_SHADER_ROW_OLD");
    return k;
}

inline bool blur_level_old() {
    static const bool k = quality_switch("OMC_BLUR_LEVEL_OLD");
    return k;
}

inline bool effects_share_old() {
    static const bool k = quality_switch("OMC_EFFECTS_SHARE_OLD");
    return k;
}

inline bool normal_row_old() {
    static const bool k = quality_switch("OMC_NORMAL_ROW_OLD");
    return k;
}

inline bool painted_row_old() {
    static const bool k = quality_switch("OMC_PAINTED_ROW_OLD");
    return k;
}

inline bool water_shadow_old() {
    static const bool k = quality_switch("OMC_WATER_SHADOW_ROW_OLD");
    return k;
}

inline bool kept_of_quarters(std::uint64_t which, int quarters) {
    const std::uint64_t q = std::uint64_t(quarters);
    return (which % 4 * q + 3) / 4 < ((which % 4 + 1) * q + 3) / 4;
}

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
    std::uint8_t texture_level = 3;
    std::uint8_t lighting_level = 3;
    std::uint8_t post_level = 3;
    std::uint8_t ssao_level = 0;
    std::uint8_t film_level = 3;
    bool reflections = true;
    PortraitView portraits = PortraitView::Moving;

    int texture_cut() const { return texture_level == 0 ? 2 : texture_level == 1 ? 1 : 0; }
    int lighting() const { return lighting_row_old() || shader_level > 1 ? int(lighting_level) : 0; }
    std::size_t light_limit() const {
        if (!shader_row_old() && shader_level == 0) return 0;
        return lighting() == 0 ? 8 : lighting() == 1 ? 16 : 64;
    }
    bool highlights() const { return shader_row_old() ? lighting_level > 0 : shader_level > 0; }
    bool lamp_shadows() const { return lighting_row_old() || lighting() > 1; }
    bool lamp_occlusion() const { return lighting_row_old() || lighting() > 2; }
    bool soft_shadows() const { return shader_row_old() || shader_level > 1; }
    bool occlusion_in(bool story) const { return ssao_level > 0 && (ssao_place_old() || (story && shader_level > 2)); }
    bool normal_maps() const { return normal_row_old() || shader_level > 0; }
    bool painted_occlusion() const { return painted_row_old() || shader_level > 1; }
    bool water_shadows() const { return water_shadow_old() || shadows == ShadowQuality::Full; }
    int effect_quarters() const { return effects_share_old() ? 4 : std::min(int(effects_level) + 1, 4); }
    bool glow() const { return post_level > 0; }
    bool colour_change() const { return post_level > 0; }
    bool depth_blur() const { return post_level > (blur_level_old() ? 1 : 2); }
    std::size_t particle_limit() const { return !effects_share_old() ? std::size_t(-1) : effects_level == 0 ? 4096 : effects_level == 1 ? 12288 : std::size_t(-1); }
    std::size_t ribbon_limit() const { return !effects_share_old() ? std::size_t(-1) : effects_level == 0 ? 48 : effects_level == 1 ? 128 : std::size_t(-1); }
    std::size_t decal_limit() const { return !effects_share_old() ? std::size_t(-1) : effects_level == 0 ? 32 : effects_level == 1 ? 96 : std::size_t(-1); }
    int ssao_samples() const { return ssao_level == 0 ? 0 : ssao_level == 1 ? 8 : ssao_level == 2 ? 12 : 16; }
    int volume_divisor() const { return shader_level == 0 ? 2 : 1; }
    bool soft_edges() const { return shader_level > (shader_row_old() ? 0 : 1); }
    int film_side_divisor() const { return film_level < 3 ? 2 : 1; }
    int film_rate() const { return film_level == 1 ? 15 : 0; }
    bool films_still() const { return film_level == 0; }
};

inline bool graphics_rows_old() {
    static const bool k = std::getenv("OMC_GRAPHICS_ROWS_OLD") != nullptr;
    return k;
}

inline RenderQuality& render_quality() {
    static RenderQuality q;
    return q;
}

inline bool portrait_still() {
    return render_quality().portraits == PortraitView::Still || std::getenv("OMC_PORTRAIT_STILL") != nullptr;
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

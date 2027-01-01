#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/casc/storage.hpp"

namespace omc::data {
class Catalog;
struct EnvLight;
}

namespace omc::formats {
struct Model;
}

namespace omc::app {

struct ConsoleTexture {
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    bool picture = false;
    bool ok() const { return w && h && rgba.size() == std::size_t(w) * h * 4; }
};

const char* const* console_asset_roots();

constexpr std::uint32_t kConsoleFrameWidth = 992;

ConsoleTexture load_console(casc::Storage& store, int race, const data::Catalog* cat = nullptr);

inline float console_ortho_half_h(float model_span_x, float frame_w, float frame_h) {
    if (!(model_span_x > 0.0f) || !(frame_w > 0.0f) || !(frame_h > 0.0f)) return 0.0f;
    return 0.5f * model_span_x * (frame_h / frame_w);
}

struct ConsoleView {
    float half_h = 0.0f;
    float centre_z = 0.0f;
    std::uint32_t height = 0;
    const data::EnvLight* map_env = nullptr;

    float frame_w = 0.0f;
    float frame_h = 0.0f;
};

inline float& portrait_time_ms() {
    static thread_local float t = 0.0f;
    return t;
}
struct PortraitDof {
    float focus = 0.0f, start = 0.0f, end = 0.0f, amount = 0.0f, px_scale = 1.0f;
};
inline bool portrait_dof_old() {
    static const bool old = std::getenv("OMC_PORTRAIT_DOF_OLD") != nullptr;
    return old;
}
inline PortraitDof& portrait_dof() {
    static thread_local PortraitDof d;
    return d;
}
inline std::string& portrait_sequence() {
    static thread_local std::string name;
    return name;
}
inline int& portrait_load_mode() {
    static thread_local int m = 0;
    return m;
}
std::vector<std::uint8_t> render_portrait(casc::Storage& store, const formats::Model& model, float fov_rad,
                                          int cam_bone, float znear, float zfar, std::uint32_t w, std::uint32_t h,
                                          const data::EnvLight* env = nullptr);
ConsoleTexture render_console_models(casc::Storage& store, const data::Catalog& cat,
                                     const std::string& skin_id, std::uint32_t width,
                                     const ConsoleView& view = {});

const char* console_skin_id_for_race(int race);

bool& console_race_assets();

const char* console_skin_race(const std::string& skin_id);

std::string console_asset_race(const std::string& skin_id);

ConsoleTexture load_terran_console(casc::Storage& store);

bool console_fit_old();

int console_art_width(int view_w, int view_h);
struct ConsoleInfoFit {
    float scale = 1.0f, shift = 0.0f;
};
ConsoleInfoFit console_info_fit(float frame_w, float frame_h, float left, float right);

int console_source_x(int x, int view_w, int art_w, int tw);

void composite_console(std::vector<std::uint8_t>& img, std::uint32_t view_w,
                       std::uint32_t view_h, const std::uint8_t* rgba, int tw, int th, int art_w = 0);

}

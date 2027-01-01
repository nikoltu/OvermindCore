#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"

namespace omc::render {

struct ClipLayer {
    uint32_t seq = 0;
    float time_ms = 0.0f;
    float weight = 0.0f;
    int turns = 0;
};
using ClipLayers = std::vector<ClipLayer>;

struct LookAim {
    int group = -1;
    float weight = 0.0f;
    float target[3] = {0.0f, 0.0f, 0.0f};
};
using LookAims = std::vector<LookAim>;

int select_sequence(const formats::Model& model,
                    const std::vector<std::string>& tokens, uint64_t seed = 0);

int select_variation(const formats::Model& model, const std::string& token, uint64_t seed, double clock_ms, float* time_ms);

struct VariationTakes {
    std::vector<int> cands;
    uint64_t total = 0;
};
VariationTakes variation_takes(const formats::Model& model, const std::string& token);

bool warp_build_phase(const formats::Model& model, double progress, double total_ms, int& seq, float& time_ms);

struct VariationWalk {
    bool valid = false;
    uint64_t seed = 0;
    double clock_ms = 0.0;
    uint64_t loop = 0;
    double consumed_ms = 0.0;
};
int select_variation(const formats::Model& model, const VariationTakes& takes, uint64_t seed, double clock_ms, float* time_ms,
                     VariationWalk& walk);
int select_take(const formats::Model& model, int seq, uint64_t seed, uint32_t loop);

std::vector<Mat4> pose(const formats::Model& model, uint32_t seq, float time_ms);
bool region_visible(const formats::Model& model, int seq, float time_ms, std::size_t region, const ClipLayers* global = nullptr);
std::vector<Mat4> pose(const formats::Model& model, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad,
                       const ClipLayers* global = nullptr, const LookAims* look = nullptr);

std::vector<Mat4> pose_world(const formats::Model& model, uint32_t seq, float time_ms);
std::vector<Mat4> pose_world(const formats::Model& model, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad,
                             const ClipLayers* global = nullptr, const LookAims* look = nullptr);
void pose_world_into(const formats::Model& model, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global,
                     const LookAims* look, std::vector<Mat4>& world);
void skin_into(const formats::Model& model, const std::vector<Mat4>& world, std::vector<Mat4>& skin);

bool posed_bounds(const formats::Model& model, int seq, float time_ms, float mn[3], float mx[3]);

void collect_events(const formats::Model& model, uint32_t seq, float t0, float t1,
                    std::vector<formats::M3Event>& out);

int attachment_index(const formats::Model& model, const std::string& name);

void animated_layer_field(const formats::Model& model, uint32_t seq, uint16_t interp, uint16_t flags, uint32_t anim_id,
                          float time_ms, int comps, const float* fallback, float* out,
                          const ClipLayers* global = nullptr);
float animated_scalar(const formats::Model& model, uint32_t seq, const formats::M3AnimRef& ref,
                      float time_ms, float fallback, const ClipLayers* global = nullptr);
float emissive_uv_spin(const formats::Model& model, int material, int seq, float time_ms, const ClipLayers* global = nullptr);

bool attachment_transform(const formats::Model& model, const std::string& name,
                          uint32_t seq, float time_ms, Mat4& out);

struct LayerBurst {
    bool fire = false;
    float age_ms = 0.0f;
    int count = 0;
    uint32_t seq = 0;
};
LayerBurst layer_burst(const formats::Model& model, const formats::M3Particle& p, const ClipLayers& layers, float life_ms);
bool pose_holds(const formats::Model& model, std::uint32_t seq);
bool sample_track(const formats::M3Track& track, float t, uint16_t interp, int comps, float* out);
const formats::M3Track* find_track(const formats::Model& m, uint32_t seq, uint32_t anim_id);

float particle_emission_speed(const formats::Model& model, uint32_t seq, const formats::M3Particle& p, float birth_ms, float u,
                              const ClipLayers* global = nullptr);

}

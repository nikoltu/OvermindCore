#include "omc/app/drawn_body.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "omc/app/control.hpp"
#include "omc/app/model_cache_key.hpp"
#include "omc/render/anim.hpp"
#include "omc/sim/types.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kPartIndices = 384;
constexpr float kReachMargin = 1.5f;
constexpr float kTouching = 0.05f;

struct BoneBox {
    int bone = -1;
    float lo[3], hi[3];
};

struct MeshPart {
    std::size_t region = 0;
    std::size_t first = 0, end = 0;
    std::vector<BoneBox> boxes;
};

using MeshParts = std::vector<MeshPart>;

bool skinned(const formats::Model& m) {
    const std::size_t n = std::size_t(m.vertex_count) * 4;
    return !m.bones.empty() && m.vertex_bone_weights.size() >= n && m.vertex_bone_indices.size() >= n;
}

int bone_of(const formats::Model& m, std::size_t region, std::size_t v, std::size_t k) {
    const std::size_t base = region < m.regions.size() ? m.regions[region].first_bone_lookup : 0;
    const std::size_t at = base + m.vertex_bone_indices[v * 4 + k];
    const std::size_t bone = at < m.bone_lookup.size() ? m.bone_lookup[at] : 0;
    return bone < m.bones.size() ? int(bone) : 0;
}

void widen(std::vector<BoneBox>& boxes, int bone, const float* p) {
    auto it = std::find_if(boxes.begin(), boxes.end(), [bone](const BoneBox& b) { return b.bone == bone; });
    if (it == boxes.end()) {
        boxes.push_back({bone, {p[0], p[1], p[2]}, {p[0], p[1], p[2]}});
        return;
    }
    for (int c = 0; c < 3; ++c) {
        it->lo[c] = std::min(it->lo[c], p[c]);
        it->hi[c] = std::max(it->hi[c], p[c]);
    }
}

MeshParts split(const formats::Model& m) {
    MeshParts parts;
    const bool skin = skinned(m);
    const std::size_t regions = std::max<std::size_t>(m.regions.size(), 1);
    for (std::size_t r = 0; r < regions; ++r) {
        const formats::M3Region whole = m.regions.empty() ? formats::M3Region{0, m.vertex_count, 0, std::uint32_t(m.indices.size())} : m.regions[r];
        const std::size_t end = std::min<std::size_t>(std::size_t(whole.first_index) + whole.num_indices, m.indices.size());
        for (std::size_t k = whole.first_index; k + 2 < end; k += kPartIndices) {
            MeshPart part;
            part.region = r;
            part.first = k;
            part.end = std::min(k + kPartIndices, end);
            for (std::size_t i = part.first; i < part.end; ++i) {
                const std::size_t v = std::size_t(m.indices[i]) + whole.first_vertex;
                if (v >= m.vertex_count) continue;
                const float* p = &m.positions[v * 3];
                bool any = false;
                for (std::size_t b = 0; skin && b < 4; ++b) {
                    if (!m.vertex_bone_weights[v * 4 + b]) continue;
                    widen(part.boxes, bone_of(m, r, v, b), p);
                    any = true;
                }
                if (!any) widen(part.boxes, -1, p);
            }
            parts.push_back(std::move(part));
        }
    }
    return parts;
}

const MeshParts& parts_of(const formats::Model& m) {
    static std::map<std::uint64_t, MeshParts> kept;
    const std::uint64_t key = model_cache_key(&m);
    const auto it = kept.find(key);
    return it != kept.end() ? it->second : kept.emplace(key, split(m)).first->second;
}

void turn(const render::Mat4& t, const float p[3], float w, float out[3]) {
    for (int c = 0; c < 3; ++c)
        out[c] = t.m[std::size_t(c)] * p[0] + t.m[std::size_t(4 + c)] * p[1] + t.m[std::size_t(8 + c)] * p[2] + t.m[std::size_t(12 + c)] * w;
}

bool crosses(const float lo[3], const float hi[3], const float o[3], const float d[3], float limit) {
    float from = 0.0f, to = limit;
    for (int c = 0; c < 3; ++c) {
        if (std::fabs(d[c]) < 1e-12f) {
            if (o[c] < lo[c] || o[c] > hi[c]) return false;
            continue;
        }
        const float a = (lo[c] - o[c]) / d[c], b = (hi[c] - o[c]) / d[c];
        from = std::max(from, std::min(a, b));
        to = std::min(to, std::max(a, b));
    }
    return from <= to;
}

bool part_reached(const MeshPart& part, const std::vector<render::Mat4>& bones, const float o[3], const float d[3], float limit) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const BoneBox& b : part.boxes) {
        float mid[3], half[3];
        for (int c = 0; c < 3; ++c) {
            mid[c] = 0.5f * (b.lo[c] + b.hi[c]);
            half[c] = 0.5f * (b.hi[c] - b.lo[c]);
        }
        if (b.bone >= 0 && std::size_t(b.bone) < bones.size()) {
            const render::Mat4& t = bones[std::size_t(b.bone)];
            float at[3], reach[3];
            turn(t, mid, 1.0f, at);
            for (int c = 0; c < 3; ++c) {
                reach[c] = std::fabs(t.m[std::size_t(c)]) * half[0] + std::fabs(t.m[std::size_t(4 + c)]) * half[1] + std::fabs(t.m[std::size_t(8 + c)]) * half[2];
                mid[c] = at[c];
            }
            std::copy(reach, reach + 3, half);
        }
        for (int c = 0; c < 3; ++c) {
            lo[c] = std::min(lo[c], mid[c] - half[c] - 1e-3f);
            hi[c] = std::max(hi[c], mid[c] + half[c] + 1e-3f);
        }
    }
    return crosses(lo, hi, o, d, limit);
}

void place(const formats::Model& m, std::size_t region, std::size_t v, bool skin, const std::vector<render::Mat4>& bones, float out[3]) {
    const float* p = &m.positions[v * 3];
    float sum[3] = {0.0f, 0.0f, 0.0f}, all = 0.0f;
    for (std::size_t k = 0; skin && k < 4; ++k) {
        const float w = float(m.vertex_bone_weights[v * 4 + k]);
        const std::size_t bone = w > 0.0f ? std::size_t(bone_of(m, region, v, k)) : bones.size();
        if (bone >= bones.size()) continue;
        float at[3];
        turn(bones[bone], p, 1.0f, at);
        for (int c = 0; c < 3; ++c) sum[c] += w * at[c];
        all += w;
    }
    for (int c = 0; c < 3; ++c) out[c] = all > 0.0f ? sum[c] / all : p[c];
}

float triangle_t(const float a[3], const float b[3], const float c[3], const float o[3], const float d[3], bool both_sides) {
    float u[3], v[3], n[3], s[3];
    for (int k = 0; k < 3; ++k) {
        u[k] = b[k] - a[k];
        v[k] = c[k] - a[k];
        s[k] = o[k] - a[k];
    }
    for (int k = 0; k < 3; ++k) n[k] = u[(k + 1) % 3] * v[(k + 2) % 3] - u[(k + 2) % 3] * v[(k + 1) % 3];
    const float det = -(d[0] * n[0] + d[1] * n[1] + d[2] * n[2]);
    if (det == 0.0f || (det < 0.0f && !both_sides)) return -1.0f;
    float e[3];
    for (int k = 0; k < 3; ++k) e[k] = s[(k + 1) % 3] * d[(k + 2) % 3] - s[(k + 2) % 3] * d[(k + 1) % 3];
    const float x = (v[0] * e[0] + v[1] * e[1] + v[2] * e[2]) / det, y = -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]) / det;
    if (x < 0.0f || y < 0.0f || x + y > 1.0f) return -1.0f;
    return (s[0] * n[0] + s[1] * n[1] + s[2] * n[2]) / det;
}

const formats::M3Material* material_of(const formats::Model& m, std::size_t region) {
    const int at = region < m.region_material.size() ? m.region_material[region] : -1;
    return at >= 0 && std::size_t(at) < m.materials.size() ? &m.materials[std::size_t(at)] : nullptr;
}

bool region_counts(const formats::Model& m, std::size_t region, bool solid) {
    if (m.region_material.empty()) return true;
    const formats::M3Material* look = material_of(m, region);
    if (!look || look->layers.empty()) return false;
    return !solid || (look->blend_mode == formats::kBlendOpaque && look->cutout_thresh == 0);
}

}

float drawn_hit(const DrawnBody& body, const float o[3], const float d[3], bool solid, float limit) {
    if (!body.model || !body.model->vertex_count || body.model->positions.size() < std::size_t(body.model->vertex_count) * 3) return -1.0f;
    const formats::Model& m = *body.model;
    render::Mat4 inverse;
    if (!invert_mat4(body.world, inverse)) return -1.0f;
    float from[3], way[3], lo[3], hi[3];
    turn(inverse, o, 1.0f, from);
    turn(inverse, d, 0.0f, way);
    for (int c = 0; c < 3; ++c) {
        const float mid = 0.5f * (m.bounds_min[c] + m.bounds_max[c]);
        const float reach = kReachMargin * 0.5f * std::max({m.bounds_max[0] - m.bounds_min[0], m.bounds_max[1] - m.bounds_min[1], m.bounds_max[2] - m.bounds_min[2]});
        lo[c] = mid - reach;
        hi[c] = mid + reach;
    }
    if (!crosses(lo, hi, from, way, limit)) return -1.0f;
    const bool skin = skinned(m) && body.seq >= 0 && std::size_t(body.seq) < m.sequences.size();
    const std::vector<render::Mat4> bones = skin ? render::pose(m, std::uint32_t(body.seq), body.time_ms) : std::vector<render::Mat4>{};
    float best = -1.0f;
    std::size_t asked = m.regions.size() + 1;
    bool counts = false, both_sides = true;
    for (const MeshPart& part : parts_of(m)) {
        if (part.region != asked) {
            asked = part.region;
            counts = region_counts(m, asked, solid) && render::region_visible(m, body.seq, body.time_ms, asked);
            const formats::M3Material* look = material_of(m, asked);
            both_sides = !solid || m.vertex_alpha_coverage || (look && (look->flags & 0x8u) != 0);
        }
        if (!counts || !part_reached(part, bones, from, way, best >= 0.0f ? best : limit)) continue;
        const std::size_t base = m.regions.empty() ? 0 : m.regions[part.region].first_vertex;
        for (std::size_t k = part.first; k + 2 < part.end; k += 3) {
            float p[3][3];
            bool whole = true;
            for (std::size_t c = 0; c < 3; ++c) {
                const std::size_t v = std::size_t(m.indices[k + c]) + base;
                whole = whole && v < m.vertex_count;
                if (whole) place(m, part.region, v, skin, bones, p[c]);
            }
            if (!whole) continue;
            const float t = triangle_t(p[0], p[1], p[2], from, way, both_sides);
            if (t >= 0.0f && t <= limit && (best < 0.0f || t < best)) best = t;
        }
    }
    return best;
}

const LabelBox* label_at(const std::vector<LabelBox>& labels, float x, float y) {
    for (auto it = labels.rbegin(); it != labels.rend(); ++it)
        if (x >= it->x && y >= it->y && x < it->x + it->w && y < it->y + it->h) return &*it;
    return nullptr;
}

std::uint32_t body_that_answers(const BodyClick& click, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& clickable) {
    if (click.label) return click.label->unit != sim::kNoTarget && clickable(click.label->unit) ? click.label->unit : sim::kNoTarget;
    if (click.over == sim::kNoTarget) return click.over;
    float limit = click.volume_t;
    bool met = false;
    for (const DrawnBody& b : bodies)
        if (b.unit == click.over)
            if (const float t = drawn_hit(b, click.o, click.d, b.part); t >= 0.0f && (!met || t < limit)) limit = t, met = true;
    if (limit < 0.0f) return click.over;
    limit -= kTouching / std::max(std::sqrt(click.d[0] * click.d[0] + click.d[1] * click.d[1] + click.d[2] * click.d[2]), 1e-6f);
    std::uint32_t front = click.over;
    for (const DrawnBody& b : bodies) {
        if (b.unit == click.over || limit <= 0.0f) continue;
        const float t = drawn_hit(b, click.o, click.d, true, limit);
        if (t < 0.0f) continue;
        limit = t;
        front = b.unit;
    }
    return front == click.over || clickable(front) ? front : sim::kNoTarget;
}

}

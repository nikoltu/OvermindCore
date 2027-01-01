#include "omc/core/env_once.hpp"
#include <cstdlib>
#include <cstdio>
#include <cctype>
#include "omc/formats/m3.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "omc/core/byte_reader.hpp"

namespace omc::formats {

using core::ByteReader;

namespace {
uint32_t rd32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 |
           uint32_t(p[3]) << 24;
}
uint16_t rd16(const uint8_t* p) {
    return uint16_t(uint16_t(p[0]) | uint16_t(p[1]) << 8);
}
float rd_f32(const uint8_t* p) {
    uint32_t u = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 |
                 uint32_t(p[3]) << 24;
    float f;
    __builtin_memcpy(&f, &u, 4);
    return f;
}

size_t section_size(const M3& m, uint32_t index) {
    const M3Section* s = m.section_by_index(index);
    if (!s) return 0;
    size_t end = m.index_offset;
    for (const M3Section& o : m.sections)
        if (o.offset > s->offset && o.offset < end) end = o.offset;
    return end > m.data.size() || end < s->offset ? 0 : end - s->offset;
}

struct SharedBudget {
    size_t left;
    explicit SharedBudget(size_t file_size) : left(file_size * 64 + (size_t(1) << 20)) {}
    void take(size_t n) {
        if (n > left) throw std::runtime_error("m3: records share too much data");
        left -= n;
    }
};

void route_extra_uv_sets(Model& m, const std::vector<float>& uv2, const std::vector<float>& uv3) {
    const std::size_t want = std::size_t(m.vertex_count) * 2;
    const bool has2 = uv2.size() >= want, has3 = uv3.size() >= want;
    if ((!has2 && !has3) || m.regions.empty() || m.region_material.size() != m.regions.size()) return;
    const std::size_t nm = m.materials.size();
    std::vector<std::uint8_t> uses(nm, 0);
    const bool undrawn_old = std::getenv("OMC_UV_SOURCE_UNDRAWN_OLD") != nullptr;
    const bool ao_drawn = std::getenv("OMC_AO_LAYER") != nullptr;
    const bool ao_follows = !ao_drawn && std::getenv("OMC_AO_LAYER_OLD") == nullptr;
    std::vector<std::uint8_t> ao_uses(nm, 0);
    for (std::size_t i = 0; i < nm; ++i)
        for (const M3Layer& L : m.materials[i].layers) {
            if (L.raw_record.empty()) continue;
            if (ao_follows && L.usage == "AmbientOcclusion") ao_uses[i] = L.word40 == 9 ? 2 : L.word40 == 10 ? 4 : 0;
            if (!undrawn_old && (L.usage == "LightMap" || (L.usage == "AmbientOcclusion" && !ao_drawn))) continue;
            if (L.word40 == 1) uses[i] |= 1;
            if (L.word40 == 9) uses[i] |= 2;
            if (L.word40 == 10) uses[i] |= 4;
        }
    std::vector<std::vector<std::size_t>> drawn(m.regions.size());
    for (std::size_t ri = 0; ri < m.regions.size(); ++ri) {
        const int pm = m.region_material[ri];
        if (pm >= 0 && std::size_t(pm) < nm) drawn[ri].push_back(std::size_t(pm));
        const int ci = ri < m.region_composite.size() ? m.region_composite[ri] : -1;
        if (ci < 0 || std::size_t(ci) >= m.composites.size()) continue;
        bool first = true;
        for (const M3CompositeChild& ch : m.composites[std::size_t(ci)].children) {
            if (!ch.resolved || ch.type != 1 || ch.index >= nm) continue;
            if (first || ch.alpha > 0.0f) drawn[ri].push_back(ch.index);
            first = false;
        }
    }
    std::vector<int> slot(m.regions.size(), 0);
    bool any = false;
    for (std::size_t ri = 0; ri < m.regions.size(); ++ri) {
        std::uint8_t u = 0, ao = 0;
        for (std::size_t mi : drawn[ri]) {
            u |= uses[mi];
            ao |= ao_uses[mi];
        }
        if (!u) u = ao;
        if (u & 1) continue;
        if ((u & 2) && has2) slot[ri] = 2;
        else if ((u & 4) && !(u & 2) && has3) slot[ri] = 3;
        if (slot[ri]) any = true;
    }
    if (!any) return;
    if (m.uvs1.size() < want) m.uvs1.assign(want, 0.0f);
    for (std::size_t ri = 0; ri < m.regions.size(); ++ri) {
        if (!slot[ri]) continue;
        const std::vector<float>& src = slot[ri] == 2 ? uv2 : uv3;
        const M3Region& r = m.regions[ri];
        for (std::uint32_t v = r.first_vertex; v < r.first_vertex + r.num_vertices && v < m.vertex_count; ++v) {
            m.uvs1[std::size_t(v) * 2] = src[std::size_t(v) * 2];
            m.uvs1[std::size_t(v) * 2 + 1] = src[std::size_t(v) * 2 + 1];
        }
    }
    for (std::size_t mi = 0; mi < nm; ++mi) {
        const std::uint8_t own = uses[mi] ? uses[mi] : ao_uses[mi];
        int need = (own & 2) ? 2 : (own & 4) ? 3 : 0;
        if (!need || (uses[mi] & 1)) continue;
        bool all = false;
        for (std::size_t ri = 0; ri < m.regions.size(); ++ri)
            for (std::size_t d : drawn[ri])
                if (d == mi) {
                    if (slot[ri] != need) need = 0;
                    all = true;
                }
        if (!all || !need) continue;
        const std::uint32_t from = need == 2 ? 9u : 10u;
        for (M3Layer& L : m.materials[mi].layers)
            if (!L.raw_record.empty() && L.word40 == from) L.word40 = 1;
    }
}
}

std::string m3_tag(uint32_t tag) {
    char c[4] = {char((tag >> 24) & 0xFF), char((tag >> 16) & 0xFF),
                 char((tag >> 8) & 0xFF), char(tag & 0xFF)};
    std::string s;
    for (char ch : c)
        s += (ch >= 32 && ch < 127) ? ch : '?';
    return s;
}

M3 M3::parse(std::vector<uint8_t> bytes) {
    ByteReader r(bytes);
    if (bytes.size() < 24 || r.u8() != '4' || r.u8() != '3' || r.u8() != 'D' ||
        r.u8() != 'M')
        throw std::runtime_error("m3: not an MD34 model");

    M3 m;
    m.index_offset = r.u32le();
    m.index_entries = r.u32le();
    r.u32le();
    m.modl_index = r.u32le();

    const uint64_t table_end =
        uint64_t(m.index_offset) + uint64_t(m.index_entries) * 16;
    if (m.index_offset < 24 || table_end > bytes.size())
        throw std::runtime_error("m3: section table out of range");

    m.sections.reserve(m.index_entries);
    r.seek(m.index_offset);
    for (uint32_t i = 0; i < m.index_entries; ++i) {
        M3Section s;
        s.tag = r.u32le();
        s.offset = r.u32le();
        s.count = r.u32le();
        s.version = r.u32le();
        m.sections.push_back(s);
    }
    if (const M3Section* modl = m.section_by_index(m.modl_index))
        m.modl_version = modl->version;
    m.data = std::move(bytes);
    return m;
}

M3Ref M3::read_ref(size_t offset) const {
    M3Ref ref;
    if (offset + 12 > data.size()) return ref;
    ByteReader r(data.data(), data.size());
    r.seek(offset);
    ref.count = r.u32le();
    ref.index = r.u32le();
    ref.flags = r.u32le();
    return ref;
}

std::string M3::char_ref(const M3Ref& r) const {
    const M3Section* cs = section_by_index(r.index);
    if (!cs || r.count == 0 || cs->offset > data.size() || r.count > data.size() - cs->offset) return {};
    std::string s(reinterpret_cast<const char*>(&data[cs->offset]), r.count);
    if (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

uint32_t M3::first_section_with_tag(const char* tag4) const {
    for (uint32_t i = 0; i < sections.size(); ++i)
        if (m3_tag(sections[i].tag) == tag4) return i;
    return UINT32_MAX;
}

std::vector<uint32_t> M3::u32_array(const M3Ref& r) const {
    std::vector<uint32_t> out;
    const M3Section* s = section_by_index(r.index);
    if (!s) return out;
    for (uint32_t i = 0; i < r.count; ++i) {
        size_t o = s->offset + size_t(i) * 4;
        if (o + 4 > data.size()) break;
        out.push_back(rd32(&data[o]));
    }
    return out;
}

std::vector<uint8_t> M3::section_bytes(uint32_t index) const {
    const M3Section* s = section_by_index(index);
    if (!s) return {};
    size_t start = s->offset;
    size_t end = index_offset;
    for (const M3Section& o : sections)
        if (o.offset > start && o.offset < end) end = o.offset;
    if (start > data.size() || end > data.size() || end < start) return {};
    return std::vector<uint8_t>(data.begin() + start, data.begin() + end);
}

Model M3::decode_model() const {
    const M3Section* modl = section_by_index(modl_index);
    if (!modl) throw std::runtime_error("m3: no MODL section");
    size_t o = modl->offset;
    if (o + 164 > data.size()) throw std::runtime_error("m3: MODL truncated");

    Model m;
    auto ref = [&](size_t off) { return read_ref(off); };
    m.name = model_name();
    M3Ref bones = ref(o + 80);
    m.vertex_flags = rd32(&data[o + 96]);
    M3Ref vertices = ref(o + 100);
    M3Ref divisions = ref(o + 112);
    size_t bnds = o + 136;
    for (int i = 0; i < 3; ++i) m.bounds_min[i] = rd_f32(&data[bnds + i * 4]);
    for (int i = 0; i < 3; ++i) m.bounds_max[i] = rd_f32(&data[bnds + 12 + i * 4]);
    m.bounds_radius = rd_f32(&data[bnds + 24]);

    m.bone_count = bones.count;
    m.particles = decode_particles();
    m.lights = decode_lights();
    m.ribbons = decode_ribbons();
    SharedBudget budget(data.size());
    for (uint32_t si = 0; si < sections.size(); ++si) {
        if (m3_tag(sections[si].tag) != "BBSC" || sections[si].version != 0) continue;
        const M3Section& s = sections[si];
        for (uint32_t i = 0; i < s.count; ++i) {
            const size_t base = size_t(s.offset) + size_t(i) * 48;
            if (base + 48 > data.size()) break;
            budget.take(48);
            Model::Billboard bb;
            bb.bone = uint16_t(data[base + 12] | (data[base + 13] << 8));
            bb.type = uint16_t(data[base + 14] | (data[base + 15] << 8));
            if (bb.bone < bones.count) m.billboards.push_back(bb);
        }
    }
    m.projectors = decode_projectors();

    const M3Section* vsec = section_by_index(vertices.index);
    if (!vsec) throw std::runtime_error("m3: bad vertices ref");
    uint32_t vbytes = vertices.count;
    if (vsec->offset + size_t(vbytes) > data.size())
        throw std::runtime_error("m3: vertices out of range");
    const uint8_t* vbuf = &data[vsec->offset];

    auto meshless = [&]() {
        decode_materials(m);
        decode_animation(m);
        return m;
    };
    const M3Section* dsec = section_by_index(divisions.index);
    if (!dsec || divisions.count < 1) return meshless();
    M3Ref faces = read_ref(dsec->offset);
    M3Ref regions = read_ref(dsec->offset + 12);
    const M3Section* rsec = section_by_index(regions.index);
    if (!rsec || regions.count == 0) return meshless();
    if (rsec->version < 3)
        throw std::runtime_error("m3: REGN version <3 unsupported");
    uint32_t rstride = rsec->version == 5 ? 48 : rsec->version == 4 ? 40 : 36;

    uint64_t total_verts = 0, total_indices = 0;
    for (uint32_t i = 0; i < regions.count; ++i) {
        size_t r = rsec->offset + size_t(i) * rstride;
        if (r + 24 > data.size()) throw std::runtime_error("m3: REGN truncated");
        M3Region reg;
        reg.first_vertex = rd32(&data[r + 8]);
        reg.num_vertices = rd32(&data[r + 12]);
        reg.first_index = rd32(&data[r + 16]);
        reg.num_indices = rd32(&data[r + 20]);
        if (r + 28 <= data.size()) reg.first_bone_lookup = rd16(&data[r + 26]);
        if (rsec->version == 5 && r + 48 <= data.size()) {
            const float mu = rd_f32(&data[r + 40]), of = rd_f32(&data[r + 44]);
            if (std::isfinite(mu) && std::isfinite(of) && mu != 0.0f) { reg.uv_multiply = mu; reg.uv_offset = of; }
        }
        total_verts += reg.num_vertices;
        total_indices += reg.num_indices;
        m.regions.push_back(reg);
    }
    if (total_indices != faces.count)
        throw std::runtime_error("m3: Σ region indices != face count");

    if (total_verts == 0 || vbytes % total_verts != 0)
        throw std::runtime_error("m3: vertex bytes not divisible by vertex count");
    uint32_t stride = uint32_t(vbytes / total_verts);
    if (stride < 32 || stride > 64 || stride % 4 != 0)
        throw std::runtime_error("m3: implausible vertex stride");
    m.stride = stride;
    m.vertex_count = uint32_t(total_verts);

    for (const M3Region& reg : m.regions)
        if (uint64_t(reg.first_vertex) + reg.num_vertices > m.vertex_count ||
            uint64_t(reg.first_index) + reg.num_indices > faces.count)
            throw std::runtime_error("m3: region range out of bounds");

    const M3Section* fsec = section_by_index(faces.index);
    if (!fsec || fsec->offset + size_t(faces.count) * 2 > data.size())
        throw std::runtime_error("m3: bad faces (U16_) ref");
    m.indices.reserve(faces.count);
    for (uint32_t i = 0; i < faces.count; ++i)
        m.indices.push_back(rd16(&data[fsec->offset + size_t(i) * 2]));

    m.positions.reserve(size_t(m.vertex_count) * 3);
    const bool has_vertex_color = (m.vertex_flags & 0x200u) != 0;
    const uint32_t uv_off = has_vertex_color ? 28u : 24u;
    bool has_uv = stride >= uv_off + 4;
    if (has_uv) m.uvs.reserve(size_t(m.vertex_count) * 2);
    const bool has_uv1 = has_uv && (m.vertex_flags & 0x40000u) != 0 && stride >= uv_off + 12;
    static const bool kExtraUvOld = std::getenv("OMC_UV_SOURCE_EXTRA_OLD") != nullptr;
    const bool has_uv2 = !kExtraUvOld && has_uv1 && (m.vertex_flags & 0x80000u) != 0 && stride >= uv_off + 16;
    const bool has_uv3 = has_uv2 && (m.vertex_flags & 0x100000u) != 0 && stride >= uv_off + 20;
    std::vector<float> uv2, uv3;
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    m.normals.reserve(size_t(m.vertex_count) * 3);
    m.normals_w.reserve(m.vertex_count);
    m.tangents.reserve(size_t(m.vertex_count) * 4);
    if (has_uv1) m.uvs1.reserve(size_t(m.vertex_count) * 2);
    if (has_vertex_color && stride >= 28) m.vertex_colors.reserve(size_t(m.vertex_count) * 4);
    for (uint32_t i = 0; i < m.vertex_count; ++i) {
        const uint8_t* p = vbuf + size_t(i) * stride;
        for (int a = 0; a < 3; ++a) {
            float v = rd_f32(p + a * 4);
            m.positions.push_back(v);
            if (v < mn[a]) mn[a] = v;
            if (v > mx[a]) mx[a] = v;
        }
        if (has_uv) {
            int16_t u = int16_t(rd16(p + uv_off));
            int16_t vv = int16_t(rd16(p + uv_off + 2));
            m.uvs.push_back(float(u) / 2048.0f);
            m.uvs.push_back(float(vv) / 2048.0f);
        }
        if (has_uv1) {
            m.uvs1.push_back(float(int16_t(rd16(p + uv_off + 4))) / 2048.0f);
            m.uvs1.push_back(float(int16_t(rd16(p + uv_off + 6))) / 2048.0f);
        }
        if (has_uv2) {
            uv2.push_back(float(int16_t(rd16(p + uv_off + 8))) / 2048.0f);
            uv2.push_back(float(int16_t(rd16(p + uv_off + 10))) / 2048.0f);
        }
        if (has_uv3) {
            uv3.push_back(float(int16_t(rd16(p + uv_off + 12))) / 2048.0f);
            uv3.push_back(float(int16_t(rd16(p + uv_off + 14))) / 2048.0f);
        }
        if (has_vertex_color && stride >= 28)
            for (int a = 0; a < 4; ++a) m.vertex_colors.push_back(p[24 + a]);
        {
            for (int a = 0; a < 3; ++a) m.normals.push_back(float(p[20 + a]) / 255.0f * 2.0f - 1.0f);
            m.normals_w.push_back(p[23]);
            for (int a = 0; a < 4; ++a) m.tangents.push_back(float(p[stride - 4 + a]) / 255.0f * 2.0f - 1.0f);
        }
    }
    if (has_uv && !OMC_ENV_ONCE("OMC_NO_REGN_UV_SCALE")) {
        std::vector<char> done(m.vertex_count, 0);
        for (const M3Region& reg : m.regions) {
            if (reg.uv_multiply == 16.0f && reg.uv_offset == 0.0f) continue;
            for (uint32_t i = reg.first_vertex; i < reg.first_vertex + reg.num_vertices; ++i) {
                if (done[i]) continue;
                done[i] = 1;
                const uint8_t* p = vbuf + size_t(i) * stride;
                auto tr = [&](uint32_t off) { return float(int16_t(rd16(p + off))) / 32768.0f * reg.uv_multiply + reg.uv_offset; };
                m.uvs[size_t(i) * 2] = tr(uv_off);
                m.uvs[size_t(i) * 2 + 1] = tr(uv_off + 2);
                if (has_uv1) {
                    m.uvs1[size_t(i) * 2] = tr(uv_off + 4);
                    m.uvs1[size_t(i) * 2 + 1] = tr(uv_off + 6);
                }
                if (has_uv2) {
                    uv2[size_t(i) * 2] = tr(uv_off + 8);
                    uv2[size_t(i) * 2 + 1] = tr(uv_off + 10);
                }
                if (has_uv3) {
                    uv3[size_t(i) * 2] = tr(uv_off + 12);
                    uv3[size_t(i) * 2 + 1] = tr(uv_off + 14);
                }
            }
        }
    }
    for (int a = 0; a < 3; ++a)
        if (!(mn[a] == mn[a]) || !(mx[a] == mx[a]) ||
            mn[a] < -1e6f || mx[a] > 1e6f)
            throw std::runtime_error("m3: implausible vertex positions");

    decode_materials(m);
    route_extra_uv_sets(m, uv2, uv3);
    split_terrain_regions(m);
    decode_animation(m);
    return m;
}

namespace {
struct LayerSlot {
    const char* usage;
    int min_ver;
};
const LayerSlot kLayerSlots[] = {
    {"Diffuse", 0},    {"Decal", 0},          {"Specular", 0},
    {"Gloss", 15},     {"Emissive", 0},       {"Emissive2", 0},
    {"EnvironmentVIO", 0}, {"EnvironmentVIOMask", 0}, {"AlphaMask", 0},
    {"AlphaMask2", 0}, {"Normal", 0},         {"Height", 0},
    {"LightMap", 0},   {"AmbientOcclusion", 0}, {"Unknown0", 18},
    {"Unknown1", 18},  {"Unknown2", 18},      {"Unknown3", 18},
};
}

namespace {
struct RecordReader {
    const M3& file;
    Model& m;
    const std::vector<uint8_t>& data;
    const std::vector<M3Section>& sections;
    const size_t mo;
    SharedBudget budget;

    RecordReader(const M3& f, Model& out, size_t model_offset)
        : file(f), m(out), data(f.data), sections(f.sections), mo(model_offset), budget(f.data.size()) {}

    const M3Section* section_by_index(uint32_t i) const { return file.section_by_index(i); }
    M3Ref read_ref(size_t offset) const { return file.read_ref(offset); }
    uint32_t find_tag(const char* tag4) const { return file.first_section_with_tag(tag4); }

    std::string read_char(const M3Ref& r) {
        std::string text = file.char_ref(r);
        budget.take(text.size());
        return text;
    }
};

struct MaterialReader : RecordReader {
    const size_t modl_span = section_size(file, file.modl_index);
    uint32_t matm_idx = find_tag("MATM");
    uint32_t mat_idx = find_tag("MAT_");
    uint32_t layr_idx = find_tag("LAYR");
    const M3Section* mats = nullptr;
    uint32_t mat_count = 0;
    size_t mat_span = 0;
    std::vector<const char*> slots;
    size_t L = 0;
    uint32_t mat_rec = 0;
    std::vector<int> dis_material;

    using RecordReader::RecordReader;

    M3Ref find_ref_to(uint32_t idx) const {
        if (idx == UINT32_MAX || modl_span < 12) return {};
        for (size_t off = mo + 4; off + 12 <= mo + modl_span; off += 4) {
            M3Ref r = read_ref(off);
            if (r.index == idx && r.count == sections[idx].count && r.count > 0)
                return r;
        }
        return {};
    }

    void read_layer_anim(const M3Section* ls, const M3Ref& lr, M3Layer& layer) const {
        const size_t base = ls->offset;
        const size_t rec = ls->count ? section_size(file, lr.index) / ls->count : 0;
        auto ref = [&](size_t off, uint16_t& interp, uint16_t& flags, uint32_t& id, float* init, int n) {
            if (off + 8 + size_t(n) * 4 > rec || base + off + 8 + size_t(n) * 4 > data.size()) return;
            interp = rd16(&data[base + off]);
            flags = rd16(&data[base + off + 2]);
            id = rd32(&data[base + off + 4]);
            for (int i = 0; i < n; ++i) init[i] = rd_f32(&data[base + off + 8 + size_t(i) * 4]);
        };
        M3Layer::AnimRefs& a = layer.anim;
        if (rec >= 28 && base + 28 <= data.size())
            for (int i = 0; i < 4; ++i) a.color[i] = float(data[base + 24 + size_t(i)]) / 255.0f;
        if (rec >= 24 && base + 24 <= data.size()) {
            a.color_interp = rd16(&data[base + 16]);
            a.color_flags = rd16(&data[base + 18]);
            a.color_id = rd32(&data[base + 20]);
        }
        ref(48, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, &a.bright_mult, 1);
        ref(68, a.midtone_interp, a.midtone_flags, a.midtone_id, &a.midtone_offset, 1);
        const size_t d = ls->version > 23 ? 8 : 0;
        ref(180 + d, a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, a.uv_offset, 2);
        ref(208 + d, a.uv_angle_interp, a.uv_angle_flags, a.uv_angle_id, a.uv_angle, 3);
        ref(244 + d, a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, a.uv_tiling, 2);
        ref(312 + d, a.brightness_interp, a.brightness_flags, a.brightness_id, &a.brightness, 1);
        auto null1 = [&](size_t off, float& out) {
            if (off + 16 <= rec && base + off + 16 <= data.size()) out = rd_f32(&data[base + off + 12]);
        };
        null1(48, a.bright_mult_null);
        null1(312 + d, a.brightness_null);
        static const bool kFlipbook = std::getenv("OMC_NO_FLIPBOOK") == nullptr;
        const size_t fb = ls->version <= 23 ? 156 : 164;
        if (kFlipbook && ls->version <= 26 && rec >= fb + 20 && base + fb + 20 <= data.size()) {
            const uint32_t rows = rd32(&data[base + fb]), cols = rd32(&data[base + fb + 4]);
            if (rows >= 1 && rows <= 32 && cols >= 1 && cols <= 32 && rows * cols > 1) {
                a.flipbook_rows = rows;
                a.flipbook_cols = cols;
                a.flipbook_frame_interp = rd16(&data[base + fb + 8]);
                a.flipbook_frame_flags = rd16(&data[base + fb + 10]);
                a.flipbook_frame_id = rd32(&data[base + fb + 12]);
                a.flipbook_frame = float(rd32(&data[base + fb + 16]));
            }
        }
    }

    bool layer_from(const M3Ref& lr, const std::string& usage, M3Layer& layer) {
        if (lr.count == 0 || lr.index >= sections.size()) return false;
        const M3Section* ls = section_by_index(lr.index);
        if (!ls || m3_tag(ls->tag) != "LAYR") return false;
        M3Ref img = read_ref(ls->offset + 4);
        std::string path = read_char(img);
        static const bool no_const = std::getenv("OMC_NO_CONST_COLOUR_LAYERS") != nullptr;
        const bool const_colour = path.empty() && !no_const && ls->offset + 40 <= data.size() &&
                                  (rd32(&data[ls->offset + 36]) & 0x400u) != 0;
        if (path.empty() && !const_colour) return false;
        layer.usage = usage;
        layer.image_path = path;
        if (const_colour) {
            const uint8_t* c = &data[ls->offset + 24];
            layer.inline_rgba = {c[2], c[1], c[0], c[3]};
            layer.inline_w = layer.inline_h = 1;
            layer.const_colour = true;
        }
        if (ls->offset + 48 <= data.size()) {
            layer.word36 = rd32(&data[ls->offset + 36]);
            layer.word40 = rd32(&data[ls->offset + 40]);
            layer.word44 = rd32(&data[ls->offset + 44]);
        }
        layer.layr_version = ls->version;
        read_layer_anim(ls, lr, layer);
        const size_t rec = ls->count ? section_size(file, lr.index) / ls->count : 0;
        if (rec && ls->offset + rec <= data.size()) {
            budget.take(rec);
            layer.raw_record.assign(data.begin() + ls->offset, data.begin() + ls->offset + rec);
        }
        return true;
    }

    void read_creep_materials() {
        const uint32_t ci = find_tag("CREP");
        if (ci == UINT32_MAX) return;
        const M3Section* cs = section_by_index(ci);
        constexpr size_t kCrepBytes = 28;
        if (cs && section_size(file, ci) >= size_t(cs->count) * kCrepBytes)
            for (uint32_t k = 0; k < cs->count; ++k) {
                const size_t b = cs->offset + size_t(k) * kCrepBytes;
                if (b + kCrepBytes > data.size()) break;
                M3CreepMaterial c;
                c.name = read_char(read_ref(b));
                c.flags = rd32(&data[b + 12]);
                m.creep_materials.push_back(std::move(c));
            }
    }

    void read_material_refs() {
        M3Ref matm_ref = find_ref_to(matm_idx);
        if (!matm_ref.count) return;
        const M3Section* ms = section_by_index(matm_idx);
        for (uint32_t i = 0; i < matm_ref.count; ++i) {
            size_t r = ms->offset + size_t(i) * 8;
            if (r + 8 > data.size()) break;
            m.material_refs.push_back({rd32(&data[r]), rd32(&data[r + 4])});
        }
    }

    bool is_layer_like(const M3Ref& r) const {
        if (r.count == 0 && r.index == 0) return true;
        return r.index < sections.size() && m3_tag(sections[r.index].tag) == "LAYR";
    }

    size_t scan_block(size_t base, size_t limit) const {
        for (size_t off = base + 12; off + L * 12 <= limit; off += 4) {
            bool all = true, any_real = false;
            for (size_t k = 0; k < L; ++k) {
                M3Ref r = read_ref(off + k * 12);
                if (!is_layer_like(r)) { all = false; break; }
                if (r.count != 0 && layr_idx != UINT32_MAX) any_real = true;
            }
            if (all && any_real) return off;
        }
        return 0;
    }

    bool measure_records() {
        mats = section_by_index(mat_idx);
        M3Ref mat_ref = find_ref_to(mat_idx);
        mat_count = mat_ref.count ? mat_ref.count : mats->count;
        if (mat_count == 0) return false;
        mat_span = section_size(file, mat_idx);

        for (const LayerSlot& s : kLayerSlots)
            if (s.min_ver == 0 || int(mats->version) > s.min_ver) slots.push_back(s.usage);
        L = slots.size();

        if (size_t b0 = scan_block(mats->offset, mats->offset + mat_span)) {
            if (size_t b1 = scan_block(b0 + L * 12, mats->offset + mat_span))
                mat_rec = uint32_t(b1 - b0);
        }
        if (mat_rec == 0 || size_t(mat_count) * mat_rec > mat_span ||
            mat_span - size_t(mat_count) * mat_rec >= 16)
            mat_rec = uint32_t(mat_span / mat_count);
        return mat_rec >= 24;
    }

    void read_fields(M3Material& mat, size_t rec) {
        mat.name = read_char(read_ref(rec));
        mat.raw_record.assign(data.begin() + std::ptrdiff_t(rec), data.begin() + std::ptrdiff_t(rec + mat_rec));
        if (rec + 36 <= data.size() && mat_rec >= 36) {
            mat.flags = rd32(&data[rec + 16]);
            mat.blend_mode = rd32(&data[rec + 20]);
            mat.priority = int32_t(rd32(&data[rec + 24]));
            const uint32_t sp = rd32(&data[rec + 32]);
            std::memcpy(&mat.specularity, &sp, 4);
        }
        if (rec + 44 <= data.size() && mat_rec >= 44) mat.cutout_thresh = data[rec + 40];
        if (rec + 40 <= data.size() && mat_rec >= 40) {
            const float db = rd_f32(&data[rec + 36]);
            if (db == db && db >= 0.0f && db <= 64.0f) mat.depth_blend = db;
        }
        if (rec + 52 <= data.size() && mat_rec >= 52) {
            const float sm = rd_f32(&data[rec + 44]), em = rd_f32(&data[rec + 48]);
            if (sm == sm && sm >= 0.0f && sm <= 64.0f) mat.spec_mult = sm;
            if (em == em && em >= 0.0f && em <= 64.0f) mat.emis_mult = em;
        }
    }

    int name_score(size_t b) {
        static const char* const kw[][2] = {{"Diffuse", "diff"}, {"Normal", "norm"}, {"Specular", "spec"},
                                            {"Emissive", "emis"}};
        int sc = 0;
        for (size_t k = 0; k < L; ++k) {
            M3Ref lr = read_ref(b + k * 12);
            if (lr.count == 0 || lr.index >= sections.size()) continue;
            const M3Section* ls = section_by_index(lr.index);
            if (!ls || m3_tag(ls->tag) != "LAYR") continue;
            std::string path = read_char(read_ref(ls->offset + 4));
            for (char& c : path) c = char(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& w : kw) {
                if (path.find(w[1]) == std::string::npos) continue;
                sc += std::string(slots[k]) == w[0] ? 1 : -1;
            }
        }
        return sc;
    }

    size_t best_block(size_t block, size_t rec) {
        size_t best = block;
        int best_sc = name_score(block);
        for (size_t alt = block + 12; alt + L * 12 <= rec + mat_rec && alt <= block + 24; alt += 12) {
            bool ok = true;
            for (size_t k = 0; k < L && ok; ++k) ok = is_layer_like(read_ref(alt + k * 12));
            if (!ok) break;
            const int sc = name_score(alt);
            if (sc > best_sc) { best_sc = sc; best = alt; }
        }
        return best;
    }

    void read_layers(M3Material& mat, size_t block, size_t rec) {
        if (block + L * 12 + 12 <= rec + mat_rec && block + L * 12 + 12 <= data.size()) {
            const uint32_t op = rd32(&data[block + L * 12 + 8]);
            if (op <= 8) mat.emis_op = op;
            if (const uint32_t decal = rd32(&data[block + L * 12 + 4]); decal <= 6) mat.decal_op = decal;
            if (block + L * 12 + 16 <= rec + mat_rec && block + L * 12 + 16 <= data.size()) {
                const uint32_t op2 = rd32(&data[block + L * 12 + 12]);
                if (op2 <= 8) mat.emis2_op = op2;
            }
        }
        for (size_t k = 0; k < L; ++k) {
            M3Layer layer;
            if (layer_from(read_ref(block + k * 12), slots[k], layer)) mat.layers.push_back(std::move(layer));
        }
    }

    void read_materials() {
        for (uint32_t mi = 0; mi < mat_count; ++mi) {
            size_t rec = mats->offset + size_t(mi) * mat_rec;
            if (rec + mat_rec > data.size()) break;
            M3Material mat;
            read_fields(mat, rec);
            size_t block = scan_block(rec, rec + mat_rec);
            if (block) block = best_block(block, rec);
            if (block) read_layers(mat, block, rec);
            if (mat.blend_mode >= 6 && material_alpha_mask(mat) && !OMC_ENV_ONCE("OMC_MASKED_BLEND_OLD")) mat.blend_mode = kBlendAlphaBlend;
            m.materials.push_back(std::move(mat));
        }
    }

    void read_displacement_materials() {
        static const bool kDisplace = std::getenv("OMC_NO_DISPLACEMENT") == nullptr;
        if (const uint32_t di = find_tag("DIS_"); kDisplace && di != UINT32_MAX) {
            const M3Section* ds = section_by_index(di);
            if (ds && ds->version == 4 && section_size(file, di) >= size_t(ds->count) * 68)
                for (uint32_t k = 0; k < ds->count; ++k) {
                    const size_t b = ds->offset + size_t(k) * 68;
                    if (b + 68 > data.size()) break;
                    M3Material dm;
                    dm.name = read_char(read_ref(b));
                    dm.blend_mode = kBlendAlphaBlend;
                    dm.displace_interp = rd16(&data[b + 16]);
                    dm.displace_flags = rd16(&data[b + 18]);
                    dm.displace_id = rd32(&data[b + 20]);
                    dm.displace = rd_f32(&data[b + 24]);
                    M3Layer nl, sl;
                    if (layer_from(read_ref(b + 36), "Normal", nl)) dm.layers.push_back(std::move(nl));
                    if (layer_from(read_ref(b + 48), "AlphaMask", sl)) dm.layers.push_back(std::move(sl));
                    if (!(dm.displace > 0.0f)) dm.displace = 1e-3f;
                    dis_material.push_back(int(m.materials.size()));
                    m.materials.push_back(std::move(dm));
                }
        }
        m.displacement_materials = dis_material;
    }

    void read_volume_materials() {
        static const bool kOld = std::getenv("OMC_VOLUME_LIGHT_OLD") != nullptr || std::getenv("OMC_VOLUME_MATERIAL_OLD") != nullptr;
        const uint32_t vi = kOld ? UINT32_MAX : find_tag("VOL_");
        const M3Section* vs = vi == UINT32_MAX ? nullptr : section_by_index(vi);
        constexpr size_t kVolBytes = 84;
        if (!vs || vs->version != 0 || section_size(file, vi) < size_t(vs->count) * kVolBytes) return;
        for (uint32_t k = 0; k < vs->count; ++k) {
            const size_t b = vs->offset + size_t(k) * kVolBytes;
            if (b + kVolBytes > data.size()) break;
            M3Material vm;
            vm.name = read_char(read_ref(b));
            vm.blend_mode = kBlendAlphaBlend;
            vm.volume = true;
            vm.density_interp = rd16(&data[b + 20]);
            vm.density_flags = rd16(&data[b + 22]);
            vm.density_id = rd32(&data[b + 24]);
            vm.density = rd_f32(&data[b + 28]);
            vm.density_null = rd_f32(&data[b + 32]);
            M3Layer colour;
            if (layer_from(read_ref(b + 40), "Diffuse", colour)) vm.layers.push_back(std::move(colour));
            m.volume_materials.push_back(int(m.materials.size()));
            m.materials.push_back(std::move(vm));
        }
    }

    int composite_first_standard(uint32_t cmp_index) {
        budget.take(sections.size());
        const uint32_t ci = find_tag("CMP_");
        if (ci == UINT32_MAX) return -1;
        const M3Section* cs = section_by_index(ci);
        if (!cs || cmp_index >= cs->count) return -1;
        static const bool kSpanOld = std::getenv("OMC_COMPOSITE_SPAN_OLD") != nullptr;
        const size_t span = section_size(file, ci);
        const size_t rec = !kSpanOld && span >= size_t(cs->count) * 28 ? size_t(28) : span / std::max<uint32_t>(cs->count, 1);
        const size_t base = cs->offset + size_t(cmp_index) * rec;
        if (std::getenv("OMC_BAT_TRACE")) {
            std::fprintf(stderr, "CMP_ count %u rec %zu ver %u refs:", cs->count, rec, cs->version);
            for (size_t off = base; off + 12 <= base + rec; off += 4) { const M3Ref r = read_ref(off); if (r.index < sections.size() && r.count) std::fprintf(stderr, " @%zu->%s(%u)", off - base, m3_tag(sections[r.index].tag).c_str(), r.count); }
            std::fprintf(stderr, "\n");
        }
        for (size_t off = base; off + 12 <= base + rec; off += 4) {
            const M3Ref r = read_ref(off);
            if (r.count == 0 || r.index >= sections.size() || m3_tag(sections[r.index].tag) != "CMS_") continue;
            const M3Section* ks = section_by_index(r.index);
            const size_t kspan = section_size(file, r.index);
            const size_t krec = kspan >= size_t(ks->count) * 24 ? size_t(24) : kspan / std::max<uint32_t>(ks->count, 1);
            for (uint32_t k = 0; k < ks->count; ++k) {
                const size_t ko = ks->offset + size_t(k) * krec;
                if (krec == 0 || ko + 4 > data.size()) break;
                budget.take(krec);
                const uint32_t mref = rd32(&data[ko]);
                if (mref < m.material_refs.size() && m.material_refs[mref].type == 1 &&
                    m.material_refs[mref].index < m.materials.size())
                    return int(m.material_refs[mref].index);
            }
            return -1;
        }
        return -1;
    }

    void read_composite_children(M3Composite& cmp, const M3Section* ks, const M3Ref& kr) {
        for (uint32_t k = 0; k < ks->count && k < kr.count; ++k) {
            const size_t ko = ks->offset + size_t(k) * 24;
            if (ko + 24 > data.size()) break;
            budget.take(24);
            M3CompositeChild ch;
            ch.matref = rd32(&data[ko]);
            ch.alpha_interp = rd16(&data[ko + 4]);
            ch.alpha_flags = rd16(&data[ko + 6]);
            ch.alpha_id = rd32(&data[ko + 8]);
            ch.alpha = rd_f32(&data[ko + 12]);
            if (ch.matref < m.material_refs.size()) {
                ch.type = m.material_refs[ch.matref].type;
                ch.index = m.material_refs[ch.matref].index;
                ch.resolved = true;
            }
            cmp.children.push_back(ch);
        }
    }

    void read_composites() {
        const uint32_t ci = find_tag("CMP_");
        if (ci == UINT32_MAX) return;
        const M3Section* cs = section_by_index(ci);
        const size_t span = section_size(file, ci);
        const size_t rec = cs && span >= size_t(cs->count) * 28 ? size_t(28) : 0;
        for (uint32_t c = 0; rec && c < cs->count; ++c) {
            const size_t base = cs->offset + size_t(c) * rec;
            if (base + rec > data.size()) break;
            M3Composite cmp;
            cmp.name = read_char(read_ref(base));
            cmp.word12 = rd32(&data[base + 12]);
            const M3Ref kr = read_ref(base + 16);
            const M3Section* ks = kr.count && kr.index < sections.size() ? section_by_index(kr.index) : nullptr;
            if (ks && m3_tag(ks->tag) == "CMS_" && section_size(file, kr.index) >= size_t(ks->count) * 24)
                read_composite_children(cmp, ks, kr);
            m.composites.push_back(std::move(cmp));
        }
    }

    void assign_regions() {
        uint32_t bat_idx = find_tag("BAT_");
        if (bat_idx == UINT32_MAX || m.regions.empty()) return;
        m.region_material.assign(m.regions.size(), -1);
        m.region_composite.assign(m.regions.size(), -1);
        m.region_matref.assign(m.regions.size(), -1);
        m.region_batches.assign(m.regions.size(), 0);
        const M3Section* bs = section_by_index(bat_idx);
        for (uint32_t i = 0; i < bs->count; ++i) {
            size_t r = bs->offset + size_t(i) * 14;
            if (r + 14 > data.size()) break;
            uint32_t region = rd16(&data[r + 4]);
            uint32_t mref = rd16(&data[r + 10]);
            if (region >= m.regions.size() || mref >= m.material_refs.size()) continue;
            const M3MaterialRef& mr = m.material_refs[mref];
            if (OMC_ENV_ONCE("OMC_BAT_TRACE")) std::fprintf(stderr, "bat region %u mref %u type %u index %u\n", region, mref, mr.type, mr.index);
            if (mr.type == 1 && mr.index < m.materials.size())
                m.region_material[region] = int(mr.index);
            if (mr.type == 2 && mr.index < dis_material.size()) m.region_material[region] = dis_material[mr.index];
            if (mr.type == 5 && mr.index < m.volume_materials.size()) m.region_material[region] = m.volume_materials[mr.index];
            if (mr.type == 3) {
                const int child = composite_first_standard(mr.index);
                if (child >= 0) m.region_material[region] = child;
            }
            m.region_matref[region] = int(mref);
            m.region_composite[region] = mr.type == 3 && mr.index < m.composites.size() ? int(mr.index) : -1;
            if (m.region_batches[region] < 0xFFFFu) ++m.region_batches[region];
            if (m.region_bone.size() != m.regions.size()) m.region_bone.assign(m.regions.size(), -1);
            m.region_bone[region] = int(int16_t(rd16(&data[r + 12])));
        }
    }
};
}

void M3::decode_materials(Model& m) const {
    const M3Section* modl = section_by_index(modl_index);
    if (!modl) return;
    MaterialReader reader(*this, m, modl->offset);
    reader.read_creep_materials();
    if (reader.mat_idx == UINT32_MAX) {
        reader.read_volume_materials();
        if (!m.volume_materials.empty()) {
            reader.read_material_refs();
            reader.read_composites();
            reader.assign_regions();
            return;
        }
        if (std::getenv("OMC_TERRAIN_COMPOSITE_OLD") || first_section_with_tag("TER_") == UINT32_MAX) return;
        reader.read_material_refs();
        reader.read_composites();
        return;
    }
    reader.read_material_refs();
    if (!reader.measure_records()) return;
    reader.read_materials();
    reader.read_displacement_materials();
    reader.read_volume_materials();
    reader.read_composites();
    reader.assign_regions();
}

namespace {
bool is_printable(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char ch : s)
        if (ch < 32 || ch > 126) return false;
    return true;
}

struct AnimationReader : RecordReader {
    using RecordReader::RecordReader;

    std::vector<uint32_t> read_u32_array(const M3Ref& r) {
        std::vector<uint32_t> values = file.u32_array(r);
        budget.take(values.size() * 4);
        return values;
    }

    M3AnimRef read_anim_ref(size_t off, int comps) const {
        M3AnimRef a;
        a.interp = rd16(&data[off]);
        a.anim_flags = rd16(&data[off + 2]);
        a.anim_id = rd32(&data[off + 4]);
        for (int i = 0; i < comps && i < 4; ++i)
            a.init[i] = rd_f32(&data[off + 8 + i * 4]);
        return a;
    }

    void read_bones() {
        uint32_t bone_idx = find_tag("BONE");
        if (bone_idx != UINT32_MAX) {
            const M3Section* bs = section_by_index(bone_idx);
            for (uint32_t i = 0; i < bs->count; ++i) {
                size_t r = bs->offset + size_t(i) * 160;
                if (r + 160 > data.size()) break;
                M3Bone b;
                b.name = read_char(read_ref(r + 4));
                b.flags = rd32(&data[r + 16]);
                b.parent = int16_t(rd16(&data[r + 20]));
                b.location = read_anim_ref(r + 24, 3);
                b.rotation = read_anim_ref(r + 60, 4);
                b.scale = read_anim_ref(r + 104, 3);
                b.visibility = read_anim_ref(r + 140, 0);
                b.visibility.init[0] = float(rd32(&data[r + 148]));
                m.bones.push_back(std::move(b));
            }
        }
    }

    void read_inverse_bind() {
        uint32_t iref_idx = find_tag("IREF");
        if (iref_idx != UINT32_MAX) {
            const M3Section* is = section_by_index(iref_idx);
            const size_t iref_room = is->offset < data.size() ? (data.size() - is->offset) / 64 : 0;
            uint32_t n = is->count > iref_room ? uint32_t(iref_room) : is->count;
            m.inverse_bind.reserve(size_t(n) * 16);
            for (uint32_t i = 0; i < n; ++i)
                for (int k = 0; k < 16; ++k) {
                    size_t o = is->offset + (size_t(i) * 16 + k) * 4;
                    m.inverse_bind.push_back(o + 4 <= data.size() ? rd_f32(&data[o]) : 0.0f);
                }
        }
    }

    void read_sequences() {
        uint32_t seqs_idx = find_tag("SEQS");
        if (seqs_idx != UINT32_MAX) {
            const M3Section* ss = section_by_index(seqs_idx);
            uint32_t rec = ss->version >= 2 ? 92 : 96;
            for (uint32_t i = 0; i < ss->count; ++i) {
                size_t r = ss->offset + size_t(i) * rec;
                if (r + 40 > data.size()) break;
                M3Sequence sq;
                sq.name = read_char(read_ref(r + 8));
                sq.start_ms = rd32(&data[r + 20]);
                sq.end_ms = rd32(&data[r + 24]);
                sq.movement_speed = rd_f32(&data[r + 28]);
                sq.flags = rd32(&data[r + 32]);
                sq.frequency = rd32(&data[r + 36]);
                m.sequences.push_back(std::move(sq));
            }
        }
    }

    void read_groups() {
        uint32_t stg_idx = find_tag("STG_");
        if (stg_idx != UINT32_MAX) {
            const M3Section* gs = section_by_index(stg_idx);
            for (uint32_t i = 0; i < gs->count; ++i) {
                size_t r = gs->offset + size_t(i) * 24;
                if (r + 24 > data.size()) break;
                M3STG g;
                g.stc_indices = read_u32_array(read_ref(r + 12));
                m.stg.push_back(std::move(g));
            }
        }
    }

    void read_keys(M3Track& tr, const M3Ref& kref) const {
        const std::vector<uint8_t>& bytes = data;
        const M3Section* ks = section_by_index(kref.index);
        if (ks) {
            const size_t room = ks->offset < bytes.size() ? (bytes.size() - ks->offset) / 4 : 0;
            tr.keys.reserve(std::min(room, size_t(kref.count)));
            for (uint32_t j = 0; j < kref.count; ++j) {
                size_t o = ks->offset + size_t(j) * 4;
                if (o + 4 > bytes.size()) break;
                tr.keys.push_back(int32_t(rd32(&bytes[o])));
            }
        }
    }

    void read_values(M3Track& tr, const M3Section* vs, const M3Ref& vref, int comps) const {
        const std::vector<uint8_t>& bytes = data;
        const std::string vt = m3_tag(vs->tag);
        const auto rd = [&](size_t o, size_t n) { return o + n <= bytes.size(); };
        static const bool colour_old = std::getenv("OMC_LAYER_COLOUR_OLD") != nullptr;
        const bool colour = vt.rfind("COL", 0) == 0 || (!colour_old && vt == "?COL"), one_byte = vt == "U8__", signed_half = vt == "I16_", half = signed_half || vt == "U16_",
                   signed_word = vt == "I32_", word = signed_word || vt == "U32_" || vt == "FLAG";
        const size_t per = colour ? 4 : one_byte || half || word ? 1 : size_t(comps);
        const size_t unit = one_byte ? 1 : half ? 2 : colour || word ? 4 : per * 4;
        const size_t room = vs->offset < bytes.size() ? (bytes.size() - vs->offset) / unit + 1 : 0;
        tr.values.reserve(std::min(room, size_t(vref.count)) * per);
        for (uint32_t j = 0; j < vref.count; ++j) {
            if (colour) {
                const size_t o = vs->offset + size_t(j) * 4;
                if (!rd(o, 4)) break;
                tr.values.push_back(bytes[o + 2] / 255.0f);
                tr.values.push_back(bytes[o + 1] / 255.0f);
                tr.values.push_back(bytes[o] / 255.0f);
                tr.values.push_back(bytes[o + 3] / 255.0f);
            } else if (one_byte) {
                const size_t o = vs->offset + size_t(j);
                if (!rd(o, 1)) break;
                tr.values.push_back(float(bytes[o]));
            } else if (half) {
                const size_t o = vs->offset + size_t(j) * 2;
                if (!rd(o, 2)) break;
                const uint16_t u = rd16(&bytes[o]);
                tr.values.push_back(signed_half ? float(int16_t(u)) : float(u));
            } else if (word) {
                const size_t o = vs->offset + size_t(j) * 4;
                if (!rd(o, 4)) break;
                const uint32_t u = rd32(&bytes[o]);
                tr.values.push_back(signed_word ? float(int32_t(u)) : float(u));
            } else {
                if (!rd(vs->offset + size_t(j) * size_t(comps) * 4, 4)) break;
                for (int k = 0; k < comps; ++k) {
                    const size_t o = vs->offset + (size_t(j) * size_t(comps) + size_t(k)) * 4;
                    if (rd(o, 4)) tr.values.push_back(rd_f32(&bytes[o]));
                }
            }
        }
    }

    static constexpr size_t kEventTail = 84;

    std::string event_data(size_t base, size_t span, const std::string& name) {
        static const bool trace = std::getenv("OMC_MODEL_EVENT_TRACE") != nullptr;
        std::string text;
        for (size_t at = kEventTail; text.empty() && at + 12 <= span; at += 4) {
            const M3Ref ref = read_ref(base + at);
            const M3Section* s = ref.count > 1 ? section_by_index(ref.index) : nullptr;
            if (s && m3_tag(s->tag) == "CHAR" && ref.count <= s->count) text = read_char(ref);
            if (!is_printable(text)) text.clear();
        }
        if (trace) {
            std::fprintf(stderr, "[model event] '%s' data '%s' tail", name.c_str(), text.c_str());
            for (size_t at = kEventTail; at + 4 <= span; at += 4) std::fprintf(stderr, " %08x", unsigned(rd32(&data[base + at])));
            std::fputc('\n', stderr);
        }
        return text;
    }

    void read_events(M3Track& tr, const M3Section* vs, const M3Ref& vref) {
        const uint32_t erec =
            vs->version >= 2 ? 108 : (vs->version == 1 ? 104 : 100);
        for (uint32_t e = 0; e < vref.count; ++e) {
            size_t base = vs->offset + size_t(e) * erec;
            if (base + erec > data.size()) break;
            budget.take(erec);
            M3Event ev;
            std::string nm = read_char(read_ref(base));
            if (!is_printable(nm)) nm = read_char(read_ref(base + 4));
            ev.name = nm;
            int bi = int16_t(rd16(&data[base + 18]));
            if (bi < 0 || bi >= int(m.bones.size())) {
                int bi2 = int16_t(rd16(&data[base + 16]));
                if (bi2 >= 0 && bi2 < int(m.bones.size())) bi = bi2;
            }
            ev.bone = (bi >= 0 && bi < int(m.bones.size())) ? bi : -1;
            for (int k = 0; k < 16; ++k)
                ev.matrix[k] = rd_f32(&data[base + 20 + size_t(k) * 4]);
            ev.time_ms = e < tr.keys.size() ? tr.keys[e] : 0;
            ev.data = event_data(base, erec, nm);
            tr.events.push_back(std::move(ev));
        }
    }

    void read_track(M3Track& tr, size_t b, int slot, int comps) {
        tr.comps = uint8_t(comps);
        M3Ref kref = read_ref(b);
        M3Ref vref = read_ref(b + 20);
        read_keys(tr, kref);
        const M3Section* vs = section_by_index(vref.index);
        tr.slot = uint8_t(slot);
        if (vs && comps > 0) read_values(tr, vs, vref, comps);
        budget.take((tr.keys.size() + tr.values.size()) * 4);
        if (slot == 0 && vs && vref.count > 0) read_events(tr, vs, vref);
    }

    void read_tracks() {
        static const int kSlotComps[13] = {0, 2, 3, 4, 4, 1, 1, 1, 1, 1, 1, 1, 0};
        uint32_t stc_idx = find_tag("STC_");
        if (stc_idx != UINT32_MAX) {
            const M3Section* cs = section_by_index(stc_idx);
            for (uint32_t i = 0; i < cs->count; ++i) {
                size_t r = cs->offset + size_t(i) * 204;
                if (r + 204 > data.size()) break;
                M3STC c;
                c.name = read_char(read_ref(r));
                c.anim_ids = read_u32_array(read_ref(r + 20));
                c.anim_refs = read_u32_array(read_ref(r + 32));
                for (int slot = 0; slot < 13; ++slot) {
                    M3Ref sdref = read_ref(r + 48 + slot * 12);
                    const M3Section* sd = section_by_index(sdref.index);
                    if (!sd || sdref.count == 0) continue;
                    int comps = kSlotComps[slot];
                    for (uint32_t e = 0; e < sdref.count; ++e) {
                        size_t b = sd->offset + size_t(e) * 32;
                        if (b + 32 > data.size()) break;
                        budget.take(32);
                        M3Track tr;
                        read_track(tr, b, slot, comps);
                        c.sd[slot].push_back(std::move(tr));
                    }
                }
                m.stc.push_back(std::move(c));
            }
        }
    }

    void read_vertex_bones() {
        M3Ref vref = read_ref(mo + 100);
        const M3Section* vsec = section_by_index(vref.index);
        if (vsec && vsec->offset + size_t(m.vertex_count) * m.stride <= data.size()) {
            const uint8_t* vbuf = &data[vsec->offset];
            m.vertex_bone_weights.resize(size_t(m.vertex_count) * 4);
            m.vertex_bone_indices.resize(size_t(m.vertex_count) * 4);
            for (uint32_t i = 0; i < m.vertex_count; ++i) {
                const uint8_t* p = vbuf + size_t(i) * m.stride;
                for (int k = 0; k < 4; ++k) {
                    m.vertex_bone_weights[i * 4 + k] = p[12 + k];
                    m.vertex_bone_indices[i * 4 + k] = p[16 + k];
                }
            }
        }
        M3Ref bl = read_ref(mo + 124);
        const M3Section* bls = section_by_index(bl.index);
        const size_t bl_room = (bls && bls->offset < data.size()) ? (data.size() - bls->offset) / 2 : 0;
        if (bls)
            for (uint32_t i = 0; i < bl.count && i < bl_room; ++i) {
                size_t o = bls->offset + size_t(i) * 2;
                m.bone_lookup.push_back(o + 2 <= data.size() ? rd16(&data[o]) : 0);
            }
    }

    void read_turrets() {
        const M3Ref pref = read_ref(mo + 624);
        const M3Ref gref = read_ref(mo + 636);
        const M3Section* ps = pref.count ? section_by_index(pref.index) : nullptr;
        const M3Section* gs = gref.count ? section_by_index(gref.index) : nullptr;
        if (ps && gs && m3_tag(ps->tag) == "PATU" && m3_tag(gs->tag) == "TRGD" && ps->count == pref.count &&
            gs->count == gref.count) {
            constexpr size_t kPart = 152;
            const size_t kGroup = gs->version == 0 ? 24 : 32;
            for (uint32_t i = 0; i < ps->count; ++i) {
                const size_t r = ps->offset + size_t(i) * kPart;
                if (r + kPart > data.size()) break;
                M3TurretPart tp;
                for (int k = 0; k < 3; ++k)
                    for (int c = 0; c < 3; ++c) tp.frame[k * 3 + c] = rd_f32(&data[r + size_t(k) * 16 + size_t(c) * 4]);
                tp.bone = int(rd16(&data[r + 96]));
                tp.yaw_min = rd_f32(&data[r + 104]);
                tp.yaw_max = rd_f32(&data[r + 108]);
                tp.pitch_min = rd_f32(&data[r + 120]);
                tp.pitch_max = rd_f32(&data[r + 124]);
                for (int c = 0; c < 3; ++c) tp.pivot[c] = rd_f32(&data[r + 140 + size_t(c) * 4]);
                const float share = rd_f32(&data[r + 132]);
                if (share > 0.0f && share <= 1.0f) tp.share = share;
                m.turret_parts.push_back(tp);
            }
            for (uint32_t i = 0; i < gs->count; ++i) {
                const size_t r = gs->offset + size_t(i) * kGroup;
                if (r + kGroup > data.size()) break;
                M3TurretGroup tg;
                tg.parts = read_u32_array(read_ref(r));
                tg.name = read_char(read_ref(r + 12));
                m.turret_groups.push_back(std::move(tg));
            }
        }
    }

    void read_attachments() {
        uint32_t att_idx = find_tag("ATT_");
        if (att_idx != UINT32_MAX) {
            const M3Section* as = section_by_index(att_idx);
            for (uint32_t i = 0; i < as->count; ++i) {
                size_t r = as->offset + size_t(i) * 20;
                if (r + 20 > data.size()) break;
                M3Attachment a;
                a.name = read_char(read_ref(r + 4));
                a.bone = rd32(&data[r + 16]);
                m.attachments.push_back(std::move(a));
            }
            if (!m.attachments.empty()) {
                uint32_t bl_index = read_ref(mo + 124).index;
                for (uint32_t si = 0; si < sections.size(); ++si) {
                    if (si == bl_index || m3_tag(sections[si].tag) != "U16_") continue;
                    if (sections[si].count != uint32_t(m.attachments.size())) continue;
                    const M3Section* us = &sections[si];
                    for (uint32_t k = 0; k < us->count; ++k) {
                        size_t o = us->offset + size_t(k) * 2;
                        m.attachment_lookup.push_back(o + 2 <= data.size() ? rd16(&data[o]) : 0);
                    }
                    break;
                }
            }
        }
    }

    void read_attach_volumes() {
        if (uint32_t vol_idx = find_tag("ATVL"); vol_idx != UINT32_MAX) {
            const M3Section* vs = section_by_index(vol_idx);
            for (uint32_t i = 0; i < vs->count; ++i) {
                const size_t r = vs->offset + size_t(i) * 116;
                if (r + 116 > data.size()) break;
                M3AttachVolume v;
                v.bone = rd32(&data[r]);
                v.type = rd32(&data[r + 8]);
                std::memcpy(v.m, &data[r + 16], sizeof(v.m));
                std::memcpy(v.size, &data[r + 104], sizeof(v.size));
                m.attach_volumes.push_back(v);
            }
        }
    }

    void read_floors() {
        constexpr uint32_t kBodyVersion = 2, kShapeVersion = 1, kCanStandOn = 2, kMeshShape = 5;
        constexpr size_t kBodySize = 104, kShapeSize = 132;
        const uint32_t at = find_tag("PHRB");
        const M3Section* bodies = at == UINT32_MAX ? nullptr : section_by_index(at);
        if (!bodies || bodies->version != kBodyVersion) return;
        for (uint32_t i = 0; i < bodies->count; ++i) {
            const size_t b = bodies->offset + size_t(i) * kBodySize;
            if (b + kBodySize > data.size()) return;
            const size_t bone = rd16(&data[b + 60]);
            const M3Ref shapes = read_ref(b + 80);
            const M3Section* list = section_by_index(shapes.index);
            if (!(rd32(&data[b + 92]) & kCanStandOn) || bone >= m.bones.size() || !shapes.count || !list || list->version != kShapeVersion) continue;
            for (uint32_t k = 0; k < shapes.count && k < list->count; ++k) {
                const size_t s = list->offset + size_t(k) * kShapeSize;
                if (s + kShapeSize > data.size()) break;
                if (data[s + 68] != kMeshShape) continue;
                const M3Ref points = read_ref(s + 72), faces = read_ref(s + 96);
                const M3Section *ps = section_by_index(points.index), *fs = section_by_index(faces.index);
                if (!ps || !fs || points.count > ps->count || faces.count > fs->count || size_t(ps->offset) + size_t(points.count) * 12 > data.size() ||
                    size_t(fs->offset) + size_t(faces.count) * 2 > data.size())
                    continue;
                M3Floor floor;
                floor.bone = int(bone);
                float to_bone[16];
                for (size_t c = 0; c < 16; ++c) to_bone[c] = rd_f32(&data[s + c * 4]);
                for (uint32_t p = 0; p < points.count; ++p) {
                    float v[3];
                    for (size_t c = 0; c < 3; ++c) v[c] = rd_f32(&data[ps->offset + size_t(p) * 12 + c * 4]);
                    for (size_t c = 0; c < 3; ++c) floor.points.push_back(v[0] * to_bone[c] + v[1] * to_bone[4 + c] + v[2] * to_bone[8 + c] + to_bone[12 + c]);
                }
                for (uint32_t f = 0; f + 2 < faces.count; f += 3) {
                    uint16_t corner[3];
                    for (size_t c = 0; c < 3; ++c) corner[c] = rd16(&data[fs->offset + (size_t(f) + c) * 2]);
                    if (std::max({corner[0], corner[1], corner[2]}) < points.count) floor.faces.insert(floor.faces.end(), corner, corner + 3);
                }
                if (!floor.faces.empty()) m.floors.push_back(std::move(floor));
            }
        }
    }

    bool read_shape(size_t b, M3HitShape& s) const {
        if (b + 108 > data.size()) return false;
        s.shape = rd32(&data[b]);
        s.bone = int(int16_t(rd16(&data[b + 4])));
        for (int i = 0; i < 16; ++i) s.m[i] = rd_f32(&data[b + 8 + size_t(i) * 4]);
        for (int i = 0; i < 3; ++i) s.size[i] = rd_f32(&data[b + 96 + size_t(i) * 4]);
        return s.shape <= 2 && s.bone >= 0 && size_t(s.bone) < m.bones.size() && std::isfinite(s.size[0]) &&
               s.size[0] > 0.0f;
    }

    size_t find_tight_shape(uint32_t ssgs, uint32_t version) const {
        size_t fref = 0;
        const size_t modl_span = section_size(file, file.modl_index);
        if (ssgs != UINT32_MAX) {
            for (size_t off = mo + 4; off + 12 <= mo + modl_span; off += 4) {
                const M3Ref r = read_ref(off);
                if (r.index == ssgs && r.count == sections[ssgs].count && r.count > 0) {
                    fref = off;
                    break;
                }
            }
        } else {
            const uint32_t v = version;
                const size_t slot = v == 23 ? 696 : v == 25 ? 720 : v == 29 ? 768 : 0;
                if (slot && slot + 12 <= modl_span) fref = mo + slot;
            }
        return fref;
    }

    void read_hit_shapes(uint32_t version) {
        const uint32_t ssgs = find_tag("SSGS");
        const size_t fref = find_tight_shape(ssgs, version);
        if (fref >= mo + 108) {
            M3HitShape t;
            if (read_shape(fref - 108, t)) {
                m.hit_tight = t;
                m.has_tight_hit = true;
            }
            if (ssgs != UINT32_MAX) {
                const M3Section* fs = section_by_index(ssgs);
                for (uint32_t i = 0; fs && i < fs->count; ++i) {
                    M3HitShape s;
                    if (size_t(fs->offset) + (size_t(i) + 1) * 108 > data.size()) break;
                    if (read_shape(size_t(fs->offset) + size_t(i) * 108, s)) m.hit_fuzzy.push_back(s);
                }
            }
        }
    }
};
}

void M3::decode_animation(Model& m) const {
    const M3Section* modl = section_by_index(modl_index);
    if (!modl) return;
    AnimationReader reader(*this, m, modl->offset);
    reader.read_bones();
    reader.read_inverse_bind();
    reader.read_sequences();
    reader.read_groups();
    reader.read_tracks();
    settle_layer_colours(m);
    if (m.bones.size() > 0 && m.vertex_count > 0 && m.stride >= 20) reader.read_vertex_bones();
    if (reader.mo + 648 <= data.size()) reader.read_turrets();
    reader.read_attachments();
    reader.read_attach_volumes();
    reader.read_floors();
    reader.read_hit_shapes(modl->version);
}

std::vector<M3Event> Model::events_for_sequence(size_t seq) const {
    std::vector<M3Event> out;
    if (seq >= stg.size()) return out;
    for (uint32_t j : stg[seq].stc_indices) {
        if (j >= stc.size()) continue;
        for (const M3Track& tr : stc[j].sd[0])
            for (const M3Event& ev : tr.events) out.push_back(ev);
    }
    return out;
}

namespace {
uint32_t par_record_size(uint32_t version) {
    switch (version) {
        case 12: return 1316;
        case 14: return std::getenv("OMC_PAR_V14_OLD") ? 0u : 1356u;
        case 17: return 1460;
        case 18: return 1464;
        case 19: return 1464;
        case 21: return 1464;
        case 22: return 1484;
        case 23: return 1492;
        case 24: return 1496;
        default: return 0;
    }
}

struct ParFields {
    uint32_t mat_ref, speed_init, lifetime_init, size_start, size_end, rate_init;
    uint32_t rate_ref, max_particles, lifetime_ref;
    uint32_t add_flags;
    uint32_t color_init[3], size_mid, size_mid_at, color_mid_at, alpha_mid_at;
    uint32_t angle_x, angle_y, spread_x, spread_y, z_accel, slowdown, mass, shape, area_size, area_radius;
    uint32_t rot_init, rot_mid_at, trailing, tail2;
    uint32_t flip, flags;
    uint32_t hold, mass2, force, noise, cutout_size, cutout_radius;
    uint32_t rot_flags, smoothing, wind;
};
ParFields par_fields(uint32_t v) {
    uint32_t o = 0;
    auto add = [&](uint32_t sz) { uint32_t at = o; o += sz; return at; };
    ParFields f{};
    add(4);
    f.mat_ref = add(4);
    f.add_flags = 0xFFFFFFFFu;
    if (v >= 17) f.add_flags = add(4);
    uint32_t speed = add(20);
    add(20);
    if (v < 17) add(4);
    f.angle_x = add(20) + 8;
    f.angle_y = add(20) + 8;
    f.spread_x = add(20) + 8;
    f.spread_y = add(20) + 8;
    uint32_t life = add(20);
    add(20);
    if (v < 17) add(4);
    add(4);
    add(8);
    f.z_accel = add(4);
    f.size_mid_at = add(4);
    f.color_mid_at = add(4);
    f.alpha_mid_at = add(4);
    f.rot_mid_at = add(4);
    f.hold = 0;
    static const bool kV14Old = std::getenv("OMC_PAR_V14_OLD") != nullptr;
    const uint32_t hold_from = kV14Old ? 17u : 14u;
    if (v >= hold_from) f.hold = add(16);
    uint32_t sizes = add(36);
    f.rot_init = add(36) + 8;
    for (int k = 0; k < 3; ++k)
        f.color_init[k] = add(20) + 8;
    f.slowdown = add(4);
    if (v < 17) add(4);
    f.mass = add(4);
    f.mass2 = add(4); add(4);
    f.trailing = 0;
    if (v < 17) f.trailing = add(4);
    f.force = add(8);
    if (v >= 24) add(4);
    f.noise = add(4); add(4); add(4); add(4);
    add(4);
    uint32_t maxp = add(4);
    uint32_t rate = add(20);
    f.shape = add(4);
    f.area_size = add(36) + 8;
    f.cutout_size = add(36) + 8;
    f.area_radius = add(20) + 8;
    f.cutout_radius = add(20) + 8;
    f.tail2 = o + (v >= hold_from ? 12u : 0u);
    f.flip = o + 176 + (v >= hold_from ? 12u : 0u);
    f.flags = v == 12 ? f.flip + 480
              : (v == 17 || v == 18 || v == 19 || v == 21) ? f.flip + 484
              : (v == 22 || v == 23 || v == 24) ? f.flip + 504 : 0u;
    f.rot_flags = f.flags && v >= 18 ? f.flags + 4 : 0u;
    f.smoothing = f.flags && v >= 17 ? f.flags + (v >= 18 ? 8u : 4u) : 0u;
    f.wind = f.flags && v >= 17 ? f.flags + (v >= 18 ? 144u : 140u) : 0u;
    f.speed_init = speed + 8;
    f.lifetime_init = life + 8;
    f.size_start = sizes + 8;
    f.size_mid = sizes + 12;
    f.size_end = sizes + 16;
    f.rate_init = rate + 8;
    f.rate_ref = rate;
    f.lifetime_ref = life;
    f.max_particles = maxp;
    return f;
}
}

int particle_cap(const formats::M3Particle& p) {
    if (p.max_particles > 0) return int(std::min<uint32_t>(p.max_particles, 2048u));
    return 64;
}

float particle_speed_at(const formats::M3Particle& p, float speed, float speed2, float u) {
    return p.rand_speed2 ? speed + (speed2 - speed) * u : speed;
}

float particle_travel(float speed, float slowdown, float age) {
    return slowdown > 1e-4f ? speed * (1.0f - std::exp(-slowdown * age)) / slowdown : speed * age;
}

bool particle_area_offset(const formats::M3Particle& p, float radius, float u4, float u5, float u6, float out[3]) {
    out[0] = out[1] = out[2] = 0.0f;
    static const bool kCutoutOld = std::getenv("OMC_PAR_AREA_CUTOUT_OLD") != nullptr;
    const bool cut = !kCutoutOld && p.has_flags && (p.flags & formats::kParCutoutEmissionArea) != 0;
    const float az = u4 * 6.2831853f;
    switch (p.shape) {
        case 2: {
            const float c = cut ? std::min(std::max(0.0f, p.cutout_radius), radius) : 0.0f;
            const float r3 = c * c * c + u5 * (radius * radius * radius - c * c * c);
            const float r = std::cbrt(std::max(0.0f, r3));
            const float cz = 2.0f * u6 - 1.0f, sz = std::sqrt(std::max(0.0f, 1.0f - cz * cz));
            out[0] = r * sz * std::cos(az);
            out[1] = r * sz * std::sin(az);
            out[2] = r * cz;
            return true;
        }
        case 3: {
            out[0] = p.area_size[0] * (2.0f * u5 - 1.0f);
            out[1] = p.area_size[1] * (2.0f * u6 - 1.0f);
            out[2] = p.area_size[2] * (2.0f * u4 - 1.0f);
            if (cut) {
                float worst = 0.0f;
                for (int k = 0; k < 3; ++k) {
                    const float c = std::min(std::max(0.0f, p.cutout_size[k]), p.area_size[k]);
                    if (c <= 0.0f) { worst = 2.0f; break; }
                    worst = std::max(worst, std::fabs(out[k]) / c);
                }
                if (worst < 1.0f) {
                    const float s = worst > 1e-6f ? 1.0f / worst : 0.0f;
                    for (int k = 0; k < 3; ++k) out[k] = s > 0.0f ? out[k] * s : p.cutout_size[k];
                }
            }
            return true;
        }
        case 4:
        case 5: {
            const float c = cut ? std::min(std::max(0.0f, p.cutout_radius), radius) : 0.0f;
            const float r = std::sqrt(std::max(0.0f, c * c + u5 * (radius * radius - c * c)));
            out[0] = r * std::cos(az);
            out[1] = r * std::sin(az);
            out[2] = p.shape == 4 ? p.area_size[2] * (2.0f * u6 - 1.0f) : 0.0f;
            return true;
        }
        default: return false;
    }
}

int particle_count_at_rate(const formats::M3Particle& p, float rate) {
    if (rate > 0.0f) {
        long r = std::lround(double(rate) * double(p.lifetime));
        if (r < 1) r = 1;
        if (r > particle_cap(p)) r = particle_cap(p);
        return int(r);
    }
    return 0;
}

int particle_count(const formats::M3Particle& p) {
    if (p.emission_rate > 0.0f) {
        long r = std::lround(double(p.emission_rate) * double(p.lifetime));
        if (r < 1) r = 1;
        if (r > particle_cap(p)) r = particle_cap(p);
        return int(r);
    }
    return 0;
}

namespace {
std::string flag_names(uint32_t flags, const char* const* names, int count) {
    std::string out;
    for (int b = 0; b < 32; ++b) {
        if (!((flags >> b) & 1u)) continue;
        if (!out.empty()) out += ' ';
        if (b < count) {
            out += names[b];
        } else {
            char buf[16];
            std::snprintf(buf, sizeof buf, "0x%x", 1u << b);
            out += buf;
        }
    }
    return out;
}
}

std::string particle_flag_names(uint32_t flags) {
    static const char* const k[] = {
        "sort", "collideTerrain", "collideObjects", "spawnOnBounce", "cutoutEmissionArea", "inheritEmissionParams",
        "inheritParentVel", "sortByZHeight", "reverseIteration", "smoothRotation", "bezSmoothRotation", "smoothSize",
        "bezSmoothSize", "smoothColor", "bezSmoothColor", "litParts", "randFlipBookStart", "multiplyByGravity",
        "clampTailParts", "spawnTrailingParts", "fixLengthTailParts", "useVertexAlpha", "modelParts",
        "swapYZonModelParts", "scaleTimeByParent", "useLocalTime", "simulateOnInit", "copy"};
    return flag_names(flags, k, int(sizeof k / sizeof k[0]));
}

std::string light_flag_names(uint32_t flags) {
    static const char* const k[] = {"shadowCast", "specular", "affectedByAO", "lightOpaqueObjects",
                                    "lightTransparentObjects", "useTeamColor"};
    return flag_names(flags, k, int(sizeof k / sizeof k[0]));
}

std::vector<M3Light> M3::decode_lights() const {
    std::vector<M3Light> out;
    SharedBudget budget(data.size());
    for (uint32_t si = 0; si < sections.size(); ++si) {
        if (m3_tag(sections[si].tag) != "LITE") continue;
        const M3Section& s = sections[si];
        if (s.count == 0) continue;
        const size_t span = section_size(*this, si);
        if (span < s.count) continue;
        uint32_t rec = s.version == 7 ? 212u : 0u;
        if (rec == 0 || size_t(s.count) * rec > span || span - size_t(s.count) * rec >= 16)
            rec = uint32_t((span + s.count / 2) / s.count);
        if (rec < 164) continue;
        auto rf = [&](size_t base, uint32_t off) -> float {
            if (off + 4 > rec || base + off + 4 > data.size()) return 0.0f;
            return rd_f32(&data[base + off]);
        };
        for (uint32_t i = 0; i < s.count; ++i) {
            const size_t base = size_t(s.offset) + size_t(i) * rec;
            if (base + rec > data.size()) break;
            budget.take(rec);
            M3Light l;
            l.version = s.version;
            l.type = data[base];
            l.bone = int16_t(uint16_t(data[base + 2]) | (uint16_t(data[base + 3]) << 8));
            l.flags = rd32(&data[base + 4]);
            l.color[0] = rf(base, 24);
            l.color[1] = rf(base, 28);
            l.color[2] = rf(base, 32);
            l.intensity = rf(base, 60);
            if (rec >= 64 && base + 64 <= data.size()) {
                l.color_interp = rd16(&data[base + 16]);
                l.color_flags = rd16(&data[base + 18]);
                l.color_id = rd32(&data[base + 20]);
                l.intensity_interp = rd16(&data[base + 52]);
                l.intensity_flags = rd16(&data[base + 54]);
                l.intensity_id = rd32(&data[base + 56]);
            }
            l.attenuation_far = rf(base, 136);
            l.attenuation_near = rf(base, 160);
            l.hotspot = rf(base, 180);
            l.falloff = rf(base, 200);
            if (s.version == 7 && rec == 212) {
                auto hdr = [&](uint32_t off, uint16_t& interp, uint16_t& flags, uint32_t& id) {
                    interp = rd16(&data[base + off]);
                    flags = rd16(&data[base + off + 2]);
                    id = rd32(&data[base + off + 4]);
                };
                l.lod_cut = rd32(&data[base + 8]);
                l.shadow_lod_cut = int32_t(rd32(&data[base + 12]));
                hdr(72, l.spec_color_interp, l.spec_color_flags, l.spec_color_id);
                for (uint32_t k = 0; k < 3; ++k) l.spec_color[k] = rf(base, 80 + 4 * k);
                hdr(108, l.spec_intensity_interp, l.spec_intensity_flags, l.spec_intensity_id);
                l.spec_intensity = rf(base, 116);
                hdr(128, l.far_interp, l.far_flags, l.far_id);
                l.unknown148 = rf(base, 148);
                hdr(152, l.near_interp, l.near_flags, l.near_id);
                hdr(172, l.hotspot_interp, l.hotspot_flags, l.hotspot_id);
                hdr(192, l.falloff_interp, l.falloff_flags, l.falloff_id);
                l.has_ext = true;
            }
            out.push_back(l);
        }
    }
    return out;
}

std::vector<M3Projector> M3::decode_projectors() const {
    std::vector<M3Projector> out;
    SharedBudget budget(data.size());
    const uint32_t matm = first_section_with_tag("MATM");
    const uint32_t stbm = first_section_with_tag("STBM");
    for (uint32_t si = 0; si < sections.size(); ++si) {
        if (m3_tag(sections[si].tag) != "PROJ") continue;
        const M3Section& s = sections[si];
        if (s.count == 0 || (s.version != 4 && s.version != 5)) continue;
        const size_t span = section_size(*this, si);
        const size_t rec = 388;
        if (size_t(s.count) * rec > span) continue;
        for (uint32_t i = 0; i < s.count; ++i) {
            const size_t base = size_t(s.offset) + size_t(i) * rec;
            if (base + rec > data.size()) break;
            budget.take(rec);
            M3Projector p;
            p.version = s.version;
            p.type = rd32(&data[base]);
            p.bone = rd32(&data[base + 4]);
            p.material_ref_index = rd32(&data[base + 8]);
            for (int a = 0; a < 3; ++a) p.offset[a] = rd_f32(&data[base + 20 + size_t(a) * 4]);
            p.z_bottom = rd_f32(&data[base + 196]);
            p.z_top = rd_f32(&data[base + 216]);
            p.x_left = rd_f32(&data[base + 236]);
            p.x_right = rd_f32(&data[base + 256]);
            p.y_front = rd_f32(&data[base + 276]);
            p.y_back = rd_f32(&data[base + 296]);
            for (int k = 0; k < 6; ++k) {
                const size_t at = base + 188 + size_t(k) * 20;
                p.box_interp[k] = rd16(&data[at]);
                p.box_flags[k] = rd16(&data[at + 2]);
                p.box_id[k] = rd32(&data[at + 4]);
            }
            p.layer = rd32(&data[base + 372]);
            if (s.version == 5) {
                p.life_attack = std::max(0.0f, rd_f32(&data[base + 324]));
                p.life_hold = std::max(0.0f, rd_f32(&data[base + 332]));
                p.life_decay = std::max(0.0f, rd_f32(&data[base + 340]));
                if (!std::isfinite(p.life_attack)) p.life_attack = 0.0f;
                if (!std::isfinite(p.life_hold)) p.life_hold = 0.0f;
                if (!std::isfinite(p.life_decay)) p.life_decay = 0.0f;
            }
            if (const M3Section* ms = matm == UINT32_MAX ? nullptr : section_by_index(matm);
                ms && p.material_ref_index < ms->count && ms->offset + size_t(p.material_ref_index) * 8 + 8 <= data.size()) {
                p.material_type = rd32(&data[ms->offset + size_t(p.material_ref_index) * 8]);
                p.material_index = rd32(&data[ms->offset + size_t(p.material_ref_index) * 8 + 4]);
            }
            if (const M3Section* ss = stbm == UINT32_MAX ? nullptr : section_by_index(stbm);
                p.material_type == 9 && ss && p.material_index < ss->count) {
                const size_t sb = size_t(ss->offset) + size_t(p.material_index) * 48;
                std::string* dst[3] = {&p.diffuse, &p.normal, &p.specular};
                for (int k = 0; k < 3; ++k) {
                    if (sb + 12 + size_t(k) * 12 + 12 > data.size()) break;
                    const M3Ref lr = read_ref(sb + 12 + size_t(k) * 12);
                    if (lr.count == 0 || lr.index >= sections.size()) continue;
                    const M3Section* ls = section_by_index(lr.index);
                    if (!ls || m3_tag(ls->tag) != "LAYR" || ls->offset + 16 > data.size()) continue;
                    *dst[k] = char_ref(read_ref(ls->offset + 4));
                    budget.take(dst[k]->size());
                }
            }
            out.push_back(std::move(p));
        }
    }
    return out;
}

std::vector<M3Ribbon> M3::decode_ribbons() const {
    std::vector<M3Ribbon> out;
    SharedBudget budget(data.size());
    for (uint32_t si = 0; si < sections.size(); ++si) {
        if (m3_tag(sections[si].tag) != "RIB_") continue;
        const M3Section& s = sections[si];
        if (s.count == 0) continue;
        const size_t span = section_size(*this, si);
        struct Lay { uint32_t rec, speed, width, col[3], div, sides, srib; };
        Lay L{};
        bool known = true;
        if (s.version == 6) L = {748, 8, 208, {280, 300, 320}, 400, 404, 436};
        else if (s.version == 9) L = {0, 12, 220, {292, 312, 332}, 408, 412, 440};
        else if (s.version == 8) L = {756, 12, 220, {292, 312, 332}, 404, 408, 436};
        else known = false;
        uint32_t rec = L.rec;
        if (rec == 0 || size_t(rec) * s.count > span) {
            if (span < s.count) continue;
            rec = uint32_t(span / s.count) & ~3u;
        }
        if (rec < 8) continue;
        for (uint32_t i = 0; i < s.count; ++i) {
            const size_t base = size_t(s.offset) + size_t(i) * rec;
            if (base + rec > data.size()) break;
            budget.take(rec + 272);
            M3Ribbon r;
            r.version = s.version;
            r.bone = rd32(&data[base]);
            r.material_ref_index = rd32(&data[base + 4]);
            r.raw.assign(data.begin() + long(base), data.begin() + long(base + rec));
            if (known && L.srib + 12 <= rec) {
                auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
                r.speed = fin(rd_f32(&data[base + L.speed + 8]));
                r.width_interp = rd16(&data[base + L.width]);
                r.width_flags = rd16(&data[base + L.width + 2]);
                r.width_id = rd32(&data[base + L.width + 4]);
                for (int k = 0; k < 3; ++k) r.width[k] = std::max(0.0f, fin(rd_f32(&data[base + L.width + 8 + 4 * k])));
                for (int k = 0; k < 3; ++k) {
                    r.color_interp[k] = rd16(&data[base + L.col[k]]);
                    r.color_flags[k] = rd16(&data[base + L.col[k] + 2]);
                    r.color_id[k] = rd32(&data[base + L.col[k] + 4]);
                    const uint8_t* c = &data[base + L.col[k] + 8];
                    r.color[k][0] = float(c[2]) / 255.0f;
                    r.color[k][1] = float(c[1]) / 255.0f;
                    r.color[k][2] = float(c[0]) / 255.0f;
                    r.color[k][3] = float(c[3]) / 255.0f;
                }
                r.divisions = fin(rd_f32(&data[base + L.div]));
                r.sides = rd32(&data[base + L.sides]);
                const M3Ref sref = read_ref(base + L.srib);
                if (sref.count >= 1 && sref.index < sections.size() && m3_tag(sections[sref.index].tag) == "SRIB") {
                    const size_t sb = sections[sref.index].offset;
                    if (sb + 52 <= data.size()) r.end_bone = int32_t(rd32(&data[sb + 48]));
                    if (sb + 272 <= data.size()) r.srib_raw.assign(data.begin() + long(sb), data.begin() + long(sb + 272));
                }
                r.has_fields = true;
            }
            out.push_back(std::move(r));
        }
    }
    return out;
}

std::vector<M3Particle> M3::decode_particles() const {
    std::vector<M3Particle> out;
    SharedBudget budget(data.size());
    for (uint32_t si = 0; si < sections.size(); ++si) {
        if (m3_tag(sections[si].tag) != "PAR_") continue;
        const M3Section& s = sections[si];
        if (s.count == 0) continue;

        uint32_t rec = par_record_size(s.version);
        if (rec == 0) {
            size_t span = section_size(*this, si);
            if (span < s.count) continue;
            rec = uint32_t((span + s.count / 2) / s.count);
        }
        if (rec < 8) continue;

        ParFields f = par_fields(s.version);
        auto rf = [&](size_t base, uint32_t off) -> float {
            if (off + 4 > rec || base + off + 4 > data.size()) return 0.0f;
            return rd_f32(&data[base + off]);
        };
        for (uint32_t i = 0; i < s.count; ++i) {
            size_t base = size_t(s.offset) + size_t(i) * rec;
            if (base + 8 > data.size()) break;
            budget.take(rec);
            M3Particle p;
            p.version = s.version;
            p.bone = rd32(&data[base]);
            p.material_ref_index =
                base + f.mat_ref + 4 <= data.size() ? rd32(&data[base + f.mat_ref]) : 0;
            p.emission_speed = rf(base, f.speed_init);
            p.lifetime = rf(base, f.lifetime_init);
            p.emission_speed2 = rf(base, f.speed_init + 20);
            p.lifetime2 = rf(base, f.lifetime_init + 20);
            if (s.version < 17) {
                if (f.speed_init + 36 <= rec && base + f.speed_init + 36 <= data.size()) p.rand_speed2 = rd32(&data[base + f.speed_init + 32]) != 0;
                if (f.lifetime_init + 36 <= rec && base + f.lifetime_init + 36 <= data.size()) p.rand_life2 = rd32(&data[base + f.lifetime_init + 32]) != 0;
            }
            p.emission_rate = rf(base, f.rate_init);
            if (OMC_ENV_ONCE("OMC_PAR_OFFSETS"))
                std::fprintf(stderr, "[paroff] v%u base %zu rate %zu life %zu size %zu %zu %zu color0 %zu color1 %zu color2 %zu maxp %zu\n", unsigned(s.version), std::size_t(base),
                             std::size_t(base + f.rate_init), std::size_t(base + f.lifetime_init), std::size_t(base + f.size_start), std::size_t(base + f.size_mid), std::size_t(base + f.size_end),
                             std::size_t(base + f.color_init[0]), std::size_t(base + f.color_init[1]), std::size_t(base + f.color_init[2]), std::size_t(base + f.max_particles));
            if (f.rate_ref + 8 <= rec && base + f.rate_ref + 8 <= data.size()) {
                p.rate_interp = rd16(&data[base + f.rate_ref]);
                p.rate_anim_flags = rd16(&data[base + f.rate_ref + 2]);
                p.rate_anim_id = rd32(&data[base + f.rate_ref + 4]);
                p.life_anim_flags = rd16(&data[base + f.lifetime_ref + 2]);
                p.life_anim_id = rd32(&data[base + f.lifetime_ref + 4]);
            }
            if (f.max_particles + 4 <= rec && base + f.max_particles + 4 <= data.size())
                p.max_particles = rd32(&data[base + f.max_particles]);
            if (f.add_flags != 0xFFFFFFFFu && f.add_flags + 4 <= rec &&
                base + f.add_flags + 4 <= data.size())
                p.additional_flags = rd32(&data[base + f.add_flags]);
            if (s.version >= 17) {
                p.rand_speed2 = (p.additional_flags & 0x1u) != 0;
                p.rand_life2 = (p.additional_flags & 0x2u) != 0;
            }
            if (base + rec <= data.size())
                p.raw.assign(data.begin() + long(base), data.begin() + long(base + rec));
            static const bool kBurst = std::getenv("OMC_NO_PAR_BURST") == nullptr;
            const uint32_t burst_at = f.flip < 24u ? 0u : f.flip - 24u;
            if (kBurst && burst_at && rec >= burst_at + 12 && base + burst_at + 12 <= data.size()) {
                p.burst_interp = rd16(&data[base + burst_at]);
                p.burst_flags = rd16(&data[base + burst_at + 2]);
                p.burst_id = rd32(&data[base + burst_at + 4]);
            }
            p.size_start = rf(base, f.size_start);
            p.size_end = rf(base, f.size_end);
            if (f.color_init[2] + 4 <= rec && base + f.color_init[2] + 4 <= data.size()) {
                for (int k = 0; k < 3; ++k) {
                    const uint8_t* c = &data[base + f.color_init[k]];
                    p.color[k][0] = float(c[2]) / 255.0f;
                    p.color[k][1] = float(c[1]) / 255.0f;
                    p.color[k][2] = float(c[0]) / 255.0f;
                    p.color[k][3] = float(c[3]) / 255.0f;
                }
                p.size_mid = rf(base, f.size_mid);
                auto frac = [&](uint32_t at) {
                    float v = rf(base, at);
                    return (v > 0.0f && v < 1.0f) ? v : 0.5f;
                };
                p.size_mid_at = frac(f.size_mid_at);
                p.color_mid_at = frac(f.color_mid_at);
                p.alpha_mid_at = frac(f.alpha_mid_at);
                p.has_color = true;
            }
            if (f.area_radius + 4 <= rec && base + f.area_radius + 4 <= data.size()) {
                auto finite = [](float v) { return std::isfinite(v) ? v : 0.0f; };
                p.angle[0] = finite(rf(base, f.angle_x));
                p.angle[1] = finite(rf(base, f.angle_y));
                p.spread[0] = finite(rf(base, f.spread_x));
                p.spread[1] = finite(rf(base, f.spread_y));
                p.z_accel = finite(rf(base, f.z_accel));
                p.slowdown = std::max(0.0f, finite(rf(base, f.slowdown)));
                p.mass = finite(rf(base, f.mass));
                p.shape = rd32(&data[base + f.shape]);
                for (int k = 0; k < 3; ++k) p.area_size[k] = std::max(0.0f, finite(rf(base, f.area_size + 4 * k)));
                p.area_radius = std::max(0.0f, finite(rf(base, f.area_radius)));
                p.has_shape = p.shape <= 7;
            }
            if (p.has_color && f.tail2 + 148 <= rec && base + f.tail2 + 148 <= data.size()) {
                auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
                for (int k = 0; k < 3; ++k) p.rot[k] = fin(rf(base, f.rot_init + 4 * uint32_t(k)));
                const float rm = rf(base, f.rot_mid_at);
                p.rot_mid_at = (rm > 0.0f && rm < 1.0f) ? rm : 0.5f;
                const uint32_t t2 = f.tail2;
                p.emission_type = rd32(&data[base + t2]);
                p.rand_size2 = rd32(&data[base + t2 + 4]) != 0;
                for (int k = 0; k < 3; ++k) p.size2[k] = std::max(0.0f, fin(rf(base, t2 + 16 + 4 * uint32_t(k))));
                static const bool kRot2Old = std::getenv("OMC_PAR_ROT2_OLD") != nullptr;
                for (int k = 0; k < 3; ++k) p.rot2[k] = fin(rf(base, t2 + (kRot2Old ? 52u : 56u) + 4 * uint32_t(k)));
                p.rand_rot2 = rd32(&data[base + t2 + (kRot2Old ? 80u : 44u)]) != 0;
                p.rand_color2 = rd32(&data[base + t2 + 84]) != 0;
                for (int k = 0; k < 3; ++k) {
                    const uint8_t* c = &data[base + t2 + 88 + 20 * size_t(k) + 8];
                    p.color2[k][0] = float(c[2]) / 255.0f;
                    p.color2[k][1] = float(c[1]) / 255.0f;
                    p.color2[k][2] = float(c[0]) / 255.0f;
                    p.color2[k][3] = float(c[3]) / 255.0f;
                }
                p.has_tail2 = p.emission_type <= 8;
                if (!p.has_tail2) { p.emission_type = 0; p.rand_size2 = p.rand_rot2 = p.rand_color2 = false; }
                if (f.trailing && f.trailing + 4 <= rec) p.trailing = rd32(&data[base + f.trailing]) != 0;
            }
            if (f.flip >= 8 && f.flip + 12 <= rec && base + f.flip + 12 <= data.size()) {
                const uint16_t cols = rd16(&data[base + f.flip]), rows = rd16(&data[base + f.flip + 2]);
                const float cw = rd_f32(&data[base + f.flip + 4]), rh = rd_f32(&data[base + f.flip + 8]);
                if (cols >= 1 && cols <= 64 && rows >= 1 && rows <= 64 && std::fabs(cw - 1.0f / float(cols)) < 1e-5f &&
                    std::fabs(rh - 1.0f / float(rows)) < 1e-5f) {
                    p.flip_cols = cols;
                    p.flip_rows = rows;
                    for (int k = 0; k < 3; ++k) p.flip_phase[k] = data[base + f.flip - 8 + size_t(k)];
                    const float len = rd_f32(&data[base + f.flip - 4]);
                    p.flip_phase1_len = (std::isfinite(len) && len > 0.0f && len <= 1.0f) ? len : 1.0f;
                    if (f.flip + 52 <= rec && base + f.flip + 52 <= data.size()) {
                        const uint32_t ty = rd32(&data[base + f.flip + 44]);
                        const float lw = rd_f32(&data[base + f.flip + 48]);
                        if (ty <= 12) p.ptype = ty;
                        if (std::isfinite(lw) && lw > 0.0f && lw < 1000.0f) p.length_width = lw;
                    }
                }
                if (cols == 0 && rows == 0 && f.flip + 52 <= rec && base + f.flip + 52 <= data.size()) {
                    const uint32_t ty = rd32(&data[base + f.flip + 44]);
                    const float lw = rd_f32(&data[base + f.flip + 48]);
                    if (ty <= 12) p.ptype = ty;
                    if (std::isnormal(lw) && lw > 0.0f && lw < 1000.0f) p.length_width = lw;
                }
            }
            if (f.flags && f.flags + 4 <= rec && base + f.flags + 4 <= data.size()) {
                p.flags = rd32(&data[base + f.flags]);
                p.has_flags = true;
                if (s.version == 12 || s.version == 21) p.flip_random_start = (p.flags & 0x10000u) != 0;
            }
            {
                auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
                auto in = [&](uint32_t off, uint32_t n) { return off && off + n <= rec && base + off + n <= data.size(); };
                if (in(f.wind, 12) && in(f.smoothing, 12)) {
                    if (in(f.rot_flags, 4)) p.rotation_flags = rd32(&data[base + f.rot_flags]);
                    for (uint32_t k = 0; k < 3; ++k) p.smoothing[k] = rd32(&data[base + f.smoothing + 4 * k]);
                    p.wind_multiplier = fin(rd_f32(&data[base + f.wind]));
                    p.lod_reduce = rd32(&data[base + f.wind + 4]);
                    p.lod_cut = rd32(&data[base + f.wind + 8]);
                    p.has_ext = true;
                }
                if (in(f.mass2, 4)) p.mass2 = fin(rd_f32(&data[base + f.mass2]));
                if (in(f.hold, 16))
                    for (uint32_t k = 0; k < 4; ++k) p.hold_time[k] = fin(rd_f32(&data[base + f.hold + 4 * k]));
                if (in(f.force, 8))
                    for (uint32_t k = 0; k < 4; ++k) p.force_channels[k] = rd16(&data[base + f.force + 2 * k]);
                if (in(f.noise, 16))
                    for (uint32_t k = 0; k < 4; ++k) p.noise[k] = fin(rd_f32(&data[base + f.noise + 4 * k]));
                if (in(f.cutout_size, 12))
                    for (uint32_t k = 0; k < 3; ++k) p.cutout_size[k] = fin(rd_f32(&data[base + f.cutout_size + 4 * k]));
                if (in(f.cutout_radius, 4)) p.cutout_radius = fin(rd_f32(&data[base + f.cutout_radius]));
                if (f.area_radius >= 8 && in(f.area_radius - 8, 8)) {
                    p.area_radius_interp = rd16(&data[base + f.area_radius - 8]);
                    p.area_radius_flags = rd16(&data[base + f.area_radius - 6]);
                    p.area_radius_id = rd32(&data[base + f.area_radius - 4]);
                }
                if (f.speed_init >= 8 && in(f.speed_init - 8, 8)) {
                    p.speed_interp = rd16(&data[base + f.speed_init - 8]);
                    p.speed_flags = rd16(&data[base + f.speed_init - 6]);
                    p.speed_id = rd32(&data[base + f.speed_init - 4]);
                }
                if (in(f.speed_init + 12, 8)) {
                    p.speed2_interp = rd16(&data[base + f.speed_init + 12]);
                    p.speed2_flags = rd16(&data[base + f.speed_init + 14]);
                    p.speed2_id = rd32(&data[base + f.speed_init + 16]);
                }
                if (s.version >= 17) {
                    p.rand_mass2 = (p.additional_flags & 0x4u) != 0;
                    p.trailing_flag = (p.additional_flags & 0x8u) != 0;
                } else {
                    p.trailing_flag = p.trailing;
                }
            }
            out.push_back(p);
        }
    }
    return out;
}

uint32_t M3::bone_count() const {
    const M3Section* modl = section_by_index(modl_index);
    if (!modl) return 0;
    return read_ref(modl->offset + 80).count;
}

std::string M3::model_name() const {
    const M3Section* modl = section_by_index(modl_index);
    if (!modl) return {};
    M3Ref name = read_ref(modl->offset);
    const M3Section* cs = section_by_index(name.index);
    if (!cs) return {};
    size_t n = name.count;
    if (cs->offset + n > data.size()) return {};
    std::string s(reinterpret_cast<const char*>(data.data() + cs->offset), n);
    if (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

const M3Section* M3::section_by_tag(const std::string& tag4) const {
    for (const M3Section& s : sections)
        if (m3_tag(s.tag) == tag4) return &s;
    return nullptr;
}

}

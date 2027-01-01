#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::formats {

namespace {
uint32_t rd16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t rd32(const uint8_t* p) { return rd16(p) | rd16(p + 2) << 16; }
}

void M3::split_terrain_regions(Model& m) const {
    const uint32_t matm = first_section_with_tag("MATM"), bat = first_section_with_tag("BAT_");
    if (matm == UINT32_MAX || bat == UINT32_MAX || m.regions.empty()) return;
    const M3Section* ms = section_by_index(matm);
    const M3Section* bs = section_by_index(bat);
    if (!ms || !bs) return;
    static const bool kVolumeOld = std::getenv("OMC_VOLUME_MATERIAL_OLD") != nullptr;
    static const bool kCompositeOld = std::getenv("OMC_TERRAIN_COMPOSITE_OLD") != nullptr;
    constexpr uint32_t kCompositeMaterial = 3, kTerrainMaterial = 4, kVolumeMaterial = 5;
    const auto composite_of_terrain = [&](uint32_t index) {
        if (kCompositeOld || index >= m.composites.size() || m.composites[index].children.empty()) return false;
        for (const M3CompositeChild& child : m.composites[index].children)
            if (child.type != kTerrainMaterial) return false;
        return true;
    };
    std::vector<char> terrain(m.regions.size(), 0), other(m.regions.size(), 0), volume(m.regions.size(), 0);
    for (uint32_t i = 0; i < bs->count; ++i) {
        const size_t r = bs->offset + size_t(i) * 14;
        if (r + 14 > data.size()) break;
        const uint32_t region = rd16(&data[r + 4]), mref = rd16(&data[r + 10]);
        if (region >= m.regions.size()) continue;
        const size_t mo = ms->offset + size_t(mref) * 8;
        const bool lit_volume = !m.volume_materials.empty() && region < m.region_material.size() && m.region_material[region] >= 0 &&
                                m.materials[size_t(m.region_material[region])].volume;
        const uint32_t type = mref < ms->count && mo + 8 <= data.size() ? rd32(&data[mo]) : 0;
        if (type == kTerrainMaterial || (type == kCompositeMaterial && composite_of_terrain(rd32(&data[mo + 4])))) terrain[region] = 1;
        else if (type == kVolumeMaterial && !kVolumeOld && !lit_volume) volume[region] = 1;
        else other[region] = 1;
    }
    bool any = false;
    for (size_t i = 0; i < terrain.size(); ++i)
        if ((terrain[i] || volume[i]) && !other[i]) any = true;
    if (!any) return;
    const bool sized = m.region_material.size() == m.regions.size();
    std::vector<M3Region> keep;
    std::vector<int> keep_mat;
    const bool ext = m.region_composite.size() == m.regions.size() && m.region_matref.size() == m.regions.size() &&
                     m.region_batches.size() == m.regions.size();
    std::vector<int> keep_cmp, keep_ref;
    std::vector<uint16_t> keep_bat;
    const bool has_bone = m.region_bone.size() == m.regions.size();
    std::vector<int> keep_bone;
    for (size_t i = 0; i < m.regions.size(); ++i) {
        if (terrain[i] && !other[i]) {
            m.terrain_regions.push_back(m.regions[i]);
        } else if (!volume[i] || other[i]) {
            keep.push_back(m.regions[i]);
            if (has_bone) keep_bone.push_back(m.region_bone[i]);
            if (sized) keep_mat.push_back(m.region_material[i]);
            if (ext) {
                keep_cmp.push_back(m.region_composite[i]);
                keep_ref.push_back(m.region_matref[i]);
                keep_bat.push_back(m.region_batches[i]);
            }
        }
    }
    m.regions = std::move(keep);
    if (m.regions.empty() && m.terrain_regions.empty()) {
        m.indices.clear();
        m.vertex_count = 0;
    }
    if (has_bone) m.region_bone = std::move(keep_bone);
    if (sized) m.region_material = std::move(keep_mat);
    if (ext) {
        m.region_composite = std::move(keep_cmp);
        m.region_matref = std::move(keep_ref);
        m.region_batches = std::move(keep_bat);
    }
}

}

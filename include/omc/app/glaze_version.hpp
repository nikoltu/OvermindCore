#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::app {

inline bool glaze_key_old() {
    static const bool old = std::getenv("OMC_GLAZE_KEY_OLD") != nullptr;
    return old;
}

struct GlazeHash {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, std::size_t n) {
        const unsigned char* c = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) h = (h ^ c[i]) * 1099511628211ull;
    }
    template <typename T>
    void val(const T& v) {
        static_assert(std::is_arithmetic_v<T>);
        bytes(&v, sizeof(T));
    }
    void str(const std::string& s) {
        val(s.size());
        bytes(s.data(), s.size());
    }
    template <typename T>
    void list(const std::vector<T>& v) {
        static_assert(std::is_arithmetic_v<T>);
        val(v.size());
        bytes(v.data(), v.size() * sizeof(T));
    }
};

inline std::uint64_t glaze_version(const formats::Model& g) {
    GlazeHash s;
    s.val(g.materials.size());
    for (const formats::M3Material& m : g.materials) {
        s.str(m.name);
        s.val(m.flags);
        s.val(m.blend_mode);
        s.val(m.priority);
        s.val(m.specularity);
        s.val(m.cutout_thresh);
        s.val(m.spec_mult);
        s.val(m.spec_undimmed);
        s.val(m.spec_luma);
        s.val(m.emis_mult);
        s.val(m.displace);
        s.val(m.displace_interp);
        s.val(m.displace_flags);
        s.val(m.displace_id);
        s.val(m.emis_op);
        s.val(m.emis2_op);
        s.val(m.depth_blend);
        s.list(m.raw_record);
        s.val(m.layers.size());
        for (const formats::M3Layer& l : m.layers) {
            static_assert(sizeof(l.anim) == 132);
            s.str(l.usage);
            s.str(l.image_path);
            s.val(l.word36);
            s.val(l.word40);
            s.val(l.word44);
            s.list(l.raw_record);
            s.val(l.layr_version);
            s.bytes(&l.anim, sizeof(l.anim));
            s.list(l.inline_rgba);
            s.val(l.inline_w);
            s.val(l.inline_h);
            s.val(l.const_colour);
        }
    }
    s.val(g.material_refs.size());
    for (const formats::M3MaterialRef& r : g.material_refs) {
        s.val(r.type);
        s.val(r.index);
    }
    s.val(g.region_material.empty() ? 0 : g.region_material[0]);
    s.val(g.region_matref.empty() ? 0 : g.region_matref[0]);
    s.val(g.sequences.size());
    for (const formats::M3Sequence& q : g.sequences) {
        s.str(q.name);
        s.val(q.start_ms);
        s.val(q.end_ms);
        s.val(q.movement_speed);
        s.val(q.flags);
        s.val(q.frequency);
    }
    s.val(g.stg.size());
    for (const formats::M3STG& t : g.stg) s.list(t.stc_indices);
    s.val(g.stc.size());
    for (const formats::M3STC& t : g.stc) {
        s.str(t.name);
        s.list(t.anim_ids);
        s.list(t.anim_refs);
        for (const std::vector<formats::M3Track>& slot : t.sd) {
            s.val(slot.size());
            for (const formats::M3Track& k : slot) {
                s.list(k.keys);
                s.list(k.values);
                s.val(k.comps);
                s.val(k.slot);
                s.val(k.events.size());
                for (const formats::M3Event& e : k.events) {
                    s.str(e.name);
                    s.val(e.bone);
                    s.val(e.time_ms);
                    s.bytes(e.matrix, sizeof(e.matrix));
                }
            }
        }
    }
    return s.h;
}

}

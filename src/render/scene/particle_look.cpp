#include "particle_build.hpp"


namespace omc::render {

static void take_tile(const formats::M3Layer& L, float* out) {
    const float tu = L.anim.uv_tiling[0], tv = L.anim.uv_tiling[1];
    if (!(tu > 0.0f) || !(tv > 0.0f) || !std::isfinite(tu) || !std::isfinite(tv)) return;
    out[0] = tu;
    out[1] = tv;
}

static float layer_bright(const ParticleSource& src, const formats::M3Layer& L) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    float v = L.anim.bright_mult;
    if (inst.seq >= 0 && L.anim.bright_mult_flags != 0)
        animated_layer_field(m, src.seq, L.anim.bright_mult_interp, L.anim.bright_mult_flags, L.anim.bright_mult_id, src.time, 1,
                             &L.anim.bright_mult, &v, glayers(inst));
    return v;
}

static const char* look_picture(const ParticleFrame& pf, const ParticleSource& src, int pm, EmitterLook& look) {
    const formats::Model& m = src.m;
    const char* used = "Diffuse";
    look.tex = pf.sr.resolve_texture(m, pm, "Diffuse", -1);
    if (look.tex < 0) { look.tex = pf.sr.resolve_texture(m, pm, "Emissive", -1); used = "Emissive"; }
    if (look.tex < 0) { look.tex = pf.sr.resolve_texture(m, pm, "Emissive2", pf.sr.default_white()); used = "Emissive2"; }
    for (const formats::M3Layer& L : m.materials[size_t(pm)].layers)
        if (L.usage == used) { take_tile(L, look.tile); break; }
    for (const formats::M3Layer& L : m.materials[size_t(pm)].layers)
        if (L.usage == used) { look.bright = layer_bright(src, L); break; }
    static const bool kFlipAnySource = std::getenv("OMC_PARTICLE_FLIPBOOK_ANY_SOURCE") != nullptr;
    if (!kFlipAnySource)
        for (const formats::M3Layer& L : m.materials[size_t(pm)].layers)
            if (L.usage == used && !L.raw_record.empty()) { look.flip_uv = L.word40 == 6; break; }
    return used;
}

static void look_constant_emissive(ParticleFrame& pf, const ParticleSource& src, int pm, const char* used, EmitterLook& look) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    static const bool kConstEmis = std::getenv("OMC_NO_PARTICLE_CONST_EMISSIVE") == nullptr;
    static const bool kEmisTwice = std::getenv("OMC_PARTICLE_CONST_EMISSIVE_TWICE") != nullptr;
    if (kConstEmis && (kEmisTwice || std::string(used) == "Diffuse"))
        for (const formats::M3Layer& L : m.materials[size_t(pm)].layers)
            if (L.usage == "Emissive" && L.const_colour && L.inline_rgba.size() >= 4) {
                const float k = L.anim.bright_mult * m.materials[size_t(pm)].emis_mult;
                look.emis = pf.add_emissive({float(L.inline_rgba[0]) / 255.0f * k, float(L.inline_rgba[1]) / 255.0f * k, float(L.inline_rgba[2]) / 255.0f * k, 0.0f});
                break;
            }
    static const bool kParSel = std::getenv("OMC_PARTICLE_NO_CHANNEL_SELECT") == nullptr;
    if (kParSel)
        for (const formats::M3Layer& L : m.materials[size_t(pm)].layers)
            if (L.usage == used && !L.raw_record.empty() && L.word44 == 2) {
                static const bool kOff = std::getenv("OMC_PARTICLE_TEAM_EMIS_OP_OFF") != nullptr;
                const bool team_op = !kOff && std::string(used) == "Emissive" && m.materials[size_t(pm)].emis_op == 4;
                std::array<float, 4> te{0.0f, 0.0f, 0.0f, team_op ? 9.0f : 1.0f};
                if (team_op)
                    for (int k = 0; k < 3; ++k)
                        te[std::size_t(k)] = inst.team_emissive[3] >= 0.0f ? inst.team_emissive[k] : (inst.team[3] > 0.0f ? inst.team[k] : 0.0f);
                if (look.emis == 0 || team_op) {
                    look.emis = pf.add_emissive(te);
                } else {
                    pf.emis_table[std::size_t(look.emis)][3] = 1.0f;
                }
                break;
            }
}

static void look_emissive_picture(ParticleFrame& pf, const formats::Model& m, int pm, const char* used, EmitterLook& look) {
    static const bool kEmisImage = std::getenv("OMC_NO_PARTICLE_EMISSIVE_IMAGE") == nullptr;
    if (kEmisImage && std::string(used) == "Diffuse") {
        const formats::M3Layer* dl = nullptr;
        const formats::M3Layer* el = nullptr;
        for (const formats::M3Layer& L : m.materials[size_t(pm)].layers) {
            if (L.usage == "Diffuse") dl = &L;
            else if (L.usage == "Emissive" && !el) el = &L;
        }
        if (dl && el && !el->image_path.empty() && dl->image_path != el->image_path) {
            const int et = pf.sr.resolve_texture(m, pm, "Emissive", -1);
            const float gain = el->anim.bright_mult * m.materials[size_t(pm)].emis_mult;
            if (et >= 0 && gain > 0.0f) {
                if (look.emis == 0) {
                    look.emis = pf.add_emissive({0.0f, 0.0f, 0.0f, 0.0f});
                }
                pf.emis_tex[std::size_t(look.emis)] = et;
                pf.emis_table[std::size_t(look.emis)][3] += (el->word44 == 2 ? 2.0f : 0.0f) + 10.0f * std::round(gain * 100.0f);
            }
        }
    }
}

static void look_brightness(const ParticleFrame& pf, const ParticleSource& src, int pm, const char* used, EmitterLook& look) {
    const formats::Model& m = src.m;
    static const bool kEmisMult = std::getenv("OMC_PARTICLE_NO_EMIS_MULT") == nullptr;
    if (std::string(used) == "Diffuse" && !pf.env.no_particle_emissive) {
        const formats::M3Layer* dl = nullptr;
        const formats::M3Layer* el = nullptr;
        for (const formats::M3Layer& L : m.materials[size_t(pm)].layers) {
            if (L.usage == "Diffuse") dl = &L;
            else if (L.usage == "Emissive") el = &L;
        }
        if (dl && el && !el->image_path.empty() && dl->image_path == el->image_path) look.bright += layer_bright(src, *el) * (kEmisMult ? m.materials[size_t(pm)].emis_mult : 1.0f);
    } else if (kEmisMult && std::string(used) != "Diffuse") {
        look.bright *= m.materials[size_t(pm)].emis_mult;
    }
}

static void look_cover(const ParticleFrame& pf, const formats::Model& m, int pm, const char* used, EmitterLook& look) {
    look.blend = m.materials[size_t(pm)].blend_mode;
    look.depth = m.materials[size_t(pm)].depth_blend;
    if (look.blend > formats::kBlendAlphaAdd) look.blend = formats::kBlendAlphaBlend;
    const formats::M3Layer* dl = nullptr;
    const formats::M3Layer* el = nullptr;
    for (const formats::M3Layer& L : m.materials[size_t(pm)].layers) {
        if (L.usage == "Diffuse") dl = &L;
        else if (L.usage == "Emissive") el = &L;
    }
    look.glow = std::string(used) != "Diffuse" || (dl && el && !el->image_path.empty() && dl->image_path == el->image_path) ||
            (m.materials[size_t(pm)].flags & 0x10u) != 0;
    static const bool kPlumeProduct = std::getenv("OMC_PLUME_COVER_PRODUCT") != nullptr;
    look.mask_alone = dl && el && !el->image_path.empty() && dl->image_path == el->image_path && !kPlumeProduct;
    if (look.blend != formats::kBlendAdd && look.blend != formats::kBlendAlphaAdd && !pf.env.glow_alphablend) look.glow = false;
    if (look.glow) look.mask_alone = true;
    if (look.mask_alone && !look.glow && pf.env.par_cover_trace)
        std::fprintf(stderr, "[parcover] '%s' flags %#x painted through %s, diffuse '%s' emissive '%s', verts %u\n", m.materials[size_t(pm)].name.c_str(),
                     unsigned(m.materials[size_t(pm)].flags), used, dl ? dl->image_path.c_str() : "-", el ? el->image_path.c_str() : "-", m.vertex_count);
    look.lit = std::string(used) == "Diffuse" && !(dl && el && !el->image_path.empty() && dl->image_path == el->image_path) &&
           (m.materials[size_t(pm)].flags & 0x10u) == 0 && look.blend != formats::kBlendAdd && look.blend != formats::kBlendAlphaAdd &&
           pf.sr.tunables().rig.present && !pf.env.particle_unlit;
    if (!(m.materials[size_t(pm)].flags & 0x4u) && !pf.env.no_particle_fog)
        look.fog = (look.blend == formats::kBlendAdd || look.blend == formats::kBlendAlphaAdd) ? 2 : 1;
}

static void look_masks(const ParticleFrame& pf, const formats::Model& m, int pm, EmitterLook& look) {
    const formats::M3Material& pmat = m.materials[size_t(pm)];
    const int code = formats::material_alpha_mask_channel(pmat);
    if (const formats::M3Layer* ML = formats::material_alpha_mask(pmat); ML && code > 0) {
        look.mask = pf.sr.resolve_texture(m, pm, "AlphaMask", -1);
        if (look.mask >= 0) {
            look.mask_code = code;
            look.mask_mul = ML->anim.bright_mult;
            look.mask_add = ML->anim.midtone_offset;
            take_tile(*ML, look.tile + 2);
        }
    }
    for (const formats::M3Layer& L2 : pmat.layers) {
        if (pf.env.particle_no_mask2) break;
        if (L2.usage != "AlphaMask2" || L2.word44 < 2 || L2.word44 > 5) continue;
        look.mask2 = pf.sr.resolve_texture(m, pm, "AlphaMask2", -1);
        if (look.mask2 >= 0) {
            look.mask2_code = L2.word44 == 2 ? 1 : int(L2.word44) - 1;
            look.mask2_mul = L2.anim.bright_mult;
            look.mask2_add = L2.anim.midtone_offset;
            take_tile(L2, look.tile + 4);
        }
        break;
    }
}

static bool look_displace(const ParticleFrame& pf, const ParticleSource& src, int pdm, EmitterLook& look) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Material& dmat = m.materials[std::size_t(pdm)];
    float ds = dmat.displace;
    if (inst.seq >= 0)
        animated_layer_field(m, src.seq, dmat.displace_interp, dmat.displace_flags, dmat.displace_id, src.time, 1, &dmat.displace, &ds, glayers(inst));
    static const float kParDisplaceScale = std::getenv("OMC_DISPLACE_SCALE") ? float(std::atof(std::getenv("OMC_DISPLACE_SCALE"))) : 0.05f;
    look.disp = true;
    look.tex = -1;
    look.bright = 1.0f;
    look.blend = formats::kBlendAlphaBlend;
    look.mask = pf.sr.resolve_texture(m, pdm, "Normal", -1);
    look.mask_code = 0;
    look.mask_mul = std::clamp(ds, 0.0f, 50.0f) * kParDisplaceScale;
    look.mask_add = 0.0f;
    look.mask2 = pf.sr.resolve_texture(m, pdm, "AlphaMask", -1);
    look.mask2_code = 0;
    look.mask2_mul = 1.0f;
    look.mask2_add = 0.0f;
    look.fog = 0;
    look.depth = 0.0f;
    look.emis = 0;
    look.glow = false;
    look.mask_alone = false;
    look.lit = false;
    if (look.mask < 0) return false;
    return true;
}

bool emitter_look(ParticleFrame& pf, const ParticleSource& src, const formats::M3Particle& pe, EmitterLook& look) {
    const formats::Model& m = src.m;
    if (material_hidden(m, formats::particle_material(m, pe))) return false;
    const int pdm = formats::fx_displace_material(m, pe.material_ref_index);
    if (pdm < 0 && !formats::fx_material_drawable(m, pe.material_ref_index)) return false;
    look.tex = pf.sr.default_white();
    if (const int pm = formats::particle_material(m, pe); pm >= 0) {
        const char* used = look_picture(pf, src, pm, look);
        look_constant_emissive(pf, src, pm, used, look);
        look_emissive_picture(pf, m, pm, used, look);
        look_brightness(pf, src, pm, used, look);
        look_cover(pf, m, pm, used, look);
        if (!pf.env.no_particle_mask) look_masks(pf, m, pm, look);
    }
    return pdm < 0 || look_displace(pf, src, pdm, look);
}

}

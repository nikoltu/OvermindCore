#include "omc/render/cloak_look.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/render/anim.hpp"

namespace omc::render {

namespace {
constexpr double kBurstAheadMs = 290.0;
constexpr double kBurstSpeed = 0.6;
constexpr double kBurstEmis = 3.0;
constexpr double kBurstAdd = -0.1;
}

const char* cloak_view_name(CloakView v) {
    switch (v) {
        case CloakView::Ally: return "Ally";
        case CloakView::Detected: return "Detected";
        case CloakView::Enemy: return "Enemy";
        default: return "None";
    }
}

bool CloakModelLook::bind(const formats::Model* model, const MaskLoader& load_mask) {
    model_ = nullptr;
    composite_ = -1;
    children_.clear();
    masks_.clear();
    energy_ = Child{};
    if (!model || model->composites.empty()) return false;
    std::vector<int> displacement;
    for (std::size_t i = 0; i < model->materials.size(); ++i)
        if (model->materials[i].displace > 0.0f) displacement.push_back(int(i));
    std::map<std::string, int> mask_of;
    const formats::M3Composite& cmp = model->composites.front();
    for (const formats::M3CompositeChild& ch : cmp.children) {
        if (!ch.resolved) continue;
        Child c;
        c.alpha_interp = ch.alpha_interp;
        c.alpha_flags = ch.alpha_flags;
        c.alpha_id = ch.alpha_id;
        c.alpha = ch.alpha;
        if (ch.type == 2) {
            if (ch.index >= displacement.size()) continue;
            c.material = displacement[ch.index];
            c.displacement = true;
            children_.push_back(c);
            continue;
        }
        if (ch.type != 1 || ch.index >= model->materials.size()) continue;
        const formats::M3Material& mt = model->materials[ch.index];
        if (mt.displace > 0.0f) continue;
        bool body = false, plain_emissive = false;
        for (const formats::M3Layer& L : mt.layers) {
            if (L.usage == "Diffuse" && !L.image_path.empty()) body = true;
            if (L.usage == "Emissive" && L.image_path.empty()) plain_emissive = true;
        }
        if (!body) {
            const formats::M3Layer* em = formats::material_alpha_mask(mt);
            if (plain_emissive && energy_.material < 0 && mt.blend_mode == formats::kBlendOpaque && em && !em->image_path.empty()) {
                energy_ = c;
                energy_.material = int(ch.index);
                energy_.cutout = mt.cutout_thresh > 0;
                energy_.cutout_level = float(mt.cutout_thresh) / 255.0f;
            }
            continue;
        }
        if (mt.blend_mode == formats::kBlendOpaque) {
            c.cutout = mt.cutout_thresh > 0;
            c.cutout_level = float(mt.cutout_thresh) / 255.0f;
        } else if (mt.blend_mode != formats::kBlendAlphaBlend) {
            continue;
        }
        c.material = int(ch.index);
        if (const formats::M3Layer* mask = formats::material_alpha_mask(mt); mask && !mask->image_path.empty() && load_mask) {
            auto it = mask_of.find(mask->image_path);
            if (it == mask_of.end()) {
                std::vector<float> h = load_mask(mask->image_path);
                int slot = -1;
                if (h.size() == 256) {
                    slot = int(masks_.size());
                    masks_.push_back(std::move(h));
                }
                it = mask_of.emplace(mask->image_path, slot).first;
            }
            c.mask = it->second;
        }
        children_.push_back(c);
    }
    bool any_body = false, any_disp = false;
    for (const Child& c : children_) (c.displacement ? any_disp : any_body) = true;
    if (!any_body || !any_disp) {
        children_.clear();
        masks_.clear();
        return false;
    }
    model_ = model;
    composite_ = 0;
    return true;
}

int CloakModelLook::sequence(const std::string& comma_tokens) const {
    if (!model_ || comma_tokens.empty()) return -1;
    std::vector<std::string> toks;
    std::string cur;
    for (char ch : comma_tokens) {
        if (ch == ',') {
            if (!cur.empty()) toks.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) toks.push_back(cur);
    if (toks.empty()) return -1;
    return select_sequence(*model_, toks, 0);
}

float CloakModelLook::length_ms(int seq) const {
    if (!model_ || seq < 0 || std::size_t(seq) >= model_->sequences.size()) return 0.0f;
    return float(model_->sequences[std::size_t(seq)].length_ms());
}

float CloakModelLook::coverage(const Child& c, int seq, float time_ms) const {
    const formats::M3Material& mt = model_->materials[std::size_t(c.material)];
    const formats::M3Layer* mask = formats::material_alpha_mask(mt);
    if (!mask || c.mask < 0) return 1.0f;
    const formats::M3Layer::AnimRefs& a = mask->anim;
    float mul = a.bright_mult, add = a.midtone_offset;
    animated_layer_field(*model_, std::uint32_t(seq), a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, time_ms, 1,
                         &a.bright_mult, &mul);
    animated_layer_field(*model_, std::uint32_t(seq), a.midtone_interp, a.midtone_flags, a.midtone_id, time_ms, 1, &a.midtone_offset,
                         &add);
    if (mask->usage == "AlphaMask" && (mask->word36 & 0x10u) != 0) {
        add = mul + add;
        mul = -mul;
    }
    const std::vector<float>& h = masks_[std::size_t(c.mask)];
    float acc = 0.0f;
    for (int b = 0; b < 256; ++b) {
        if (h[std::size_t(b)] <= 0.0f) continue;
        const float v = float(b) / 255.0f * mul + add;
        if (c.cutout)
            acc += v > c.cutout_level ? h[std::size_t(b)] : 0.0f;
        else
            acc += h[std::size_t(b)] * std::min(1.0f, std::max(0.0f, v));
    }
    return std::min(1.0f, std::max(0.0f, acc));
}

CloakLook CloakModelLook::sample(int seq, float time_ms) const {
    CloakLook out;
    if (!valid() || seq < 0 || std::size_t(seq) >= model_->sequences.size()) return out;
    float clear = 1.0f, strength = 0.0f;
    for (const Child& c : children_) {
        float w = c.alpha;
        animated_layer_field(*model_, std::uint32_t(seq), c.alpha_interp, c.alpha_flags, c.alpha_id, time_ms, 1, &c.alpha, &w);
        w = std::min(1.0f, std::max(0.0f, w));
        if (w <= 0.0f) continue;
        if (c.displacement) {
            const formats::M3Material& mt = model_->materials[std::size_t(c.material)];
            float s = mt.displace;
            animated_layer_field(*model_, std::uint32_t(seq), mt.displace_interp, mt.displace_flags, mt.displace_id, time_ms, 1,
                                 &mt.displace, &s);
            strength += w * std::max(0.0f, s);
        } else {
            clear *= 1.0f - w * coverage(c, seq, time_ms);
        }
    }
    out.opacity = std::min(1.0f, std::max(0.0f, 1.0f - clear));
    out.strength = strength;
    out.energy = energy(seq, time_ms);
    for (const Child& c : children_) {
        if (c.displacement || c.mask < 0) continue;
        const bool opaque = model_->materials[std::size_t(c.material)].blend_mode == formats::kBlendOpaque;
        CloakSection& dst = opaque ? out.base : out.alpha;
        if (dst.on) continue;
        float w = c.alpha;
        animated_layer_field(*model_, std::uint32_t(seq), c.alpha_interp, c.alpha_flags, c.alpha_id, time_ms, 1, &c.alpha, &w);
        dst = section(c, std::min(1.0f, std::max(0.0f, w)), seq, time_ms);
    }
    return out;
}

int CloakModelLook::section_material() const {
    for (const Child& c : children_)
        if (!c.displacement && c.mask >= 0) return c.material;
    return -1;
}

CloakSection CloakModelLook::section(const Child& c, float w, int seq, float time_ms) const {
    CloakSection s;
    const formats::M3Material& mt = model_->materials[std::size_t(c.material)];
    const formats::M3Layer* mask = formats::material_alpha_mask(mt);
    if (!mask) return s;
    if (energy_.material >= 0) {
        const formats::M3Layer* em = formats::material_alpha_mask(model_->materials[std::size_t(energy_.material)]);
        if (!em || em->image_path != mask->image_path) return s;
    }
    const formats::M3Layer::AnimRefs& a = mask->anim;
    float mul = a.bright_mult, add = a.midtone_offset;
    animated_layer_field(*model_, std::uint32_t(seq), a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, time_ms, 1, &a.bright_mult, &mul);
    animated_layer_field(*model_, std::uint32_t(seq), a.midtone_interp, a.midtone_flags, a.midtone_id, time_ms, 1, &a.midtone_offset, &add);
    if ((mask->word36 & 0x10u) != 0) {
        add = mul + add;
        mul = -mul;
    }
    s.mul = mul;
    s.add = add;
    s.level = float(mt.cutout_thresh) / 255.0f;
    s.weight = w;
    s.channel = formats::material_alpha_mask_channel(mt);
    animated_layer_field(*model_, std::uint32_t(seq), a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, time_ms, 2, a.uv_tiling, s.tiling);
    animated_layer_field(*model_, std::uint32_t(seq), a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, time_ms, 2, a.uv_offset, s.offset);
    for (const formats::M3Layer& L : mt.layers) {
        if (L.usage != "EnvironmentVIO" || !L.image_path.empty() || !L.const_colour || L.inline_rgba.size() < 3) continue;
        const formats::M3Layer::AnimRefs& e = L.anim;
        float bm = e.bright_mult, br = e.brightness;
        animated_layer_field(*model_, std::uint32_t(seq), e.bright_mult_interp, e.bright_mult_flags, e.bright_mult_id, time_ms, 1, &e.bright_mult, &bm);
        animated_layer_field(*model_, std::uint32_t(seq), e.brightness_interp, e.brightness_flags, e.brightness_id, time_ms, 1, &e.brightness, &br);
        for (int k = 0; k < 3; ++k) s.env[k] = float(L.inline_rgba[std::size_t(k)]) / 255.0f * std::max(0.0f, bm) * std::max(0.0f, br);
        std::uint32_t fm = 0;
        float fe = 0.0f, fb = 0.0f, fs = 0.0f;
        if (formats::layer_fresnel(L, fm, fe, fb, fs)) {
            s.env_fresnel[0] = fe;
            s.env_fresnel[1] = fb;
            s.env_fresnel[2] = fs;
            s.env_fresnel[3] = float(fm);
        }
    }
    s.on = true;
    return s;
}

CloakEnergy CloakModelLook::energy(int seq, float time_ms) const {
    CloakEnergy e;
    if (energy_.material < 0) return e;
    float w = energy_.alpha;
    animated_layer_field(*model_, std::uint32_t(seq), energy_.alpha_interp, energy_.alpha_flags, energy_.alpha_id, time_ms, 1, &energy_.alpha, &w);
    w = std::min(1.0f, std::max(0.0f, w));
    if (w <= 0.0f) return e;
    const formats::M3Material& mt = model_->materials[std::size_t(energy_.material)];
    const formats::M3Layer* mask = formats::material_alpha_mask(mt);
    const formats::M3Layer* em = nullptr;
    for (const formats::M3Layer& L : mt.layers)
        if (L.usage == "Emissive") em = &L;
    if (!mask || !em) return e;
    float bright = em->anim.bright_mult;
    animated_layer_field(*model_, std::uint32_t(seq), em->anim.bright_mult_interp, em->anim.bright_mult_flags, em->anim.bright_mult_id, time_ms, 1,
                         &em->anim.bright_mult, &bright);
    float base[3] = {em->anim.color[2], em->anim.color[1], em->anim.color[0]};
    if (em->const_colour && em->inline_rgba.size() >= 3)
        for (int k = 0; k < 3; ++k) base[k] = float(em->inline_rgba[std::size_t(k)]) / 255.0f;
    for (int k = 0; k < 3; ++k) e.rgb[k] = base[k] * bright * w;
    const formats::M3Layer::AnimRefs& a = mask->anim;
    float mul = a.bright_mult, add = a.midtone_offset;
    animated_layer_field(*model_, std::uint32_t(seq), a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, time_ms, 1, &a.bright_mult, &mul);
    animated_layer_field(*model_, std::uint32_t(seq), a.midtone_interp, a.midtone_flags, a.midtone_id, time_ms, 1, &a.midtone_offset, &add);
    if ((mask->word36 & 0x10u) != 0) {
        add = mul + add;
        mul = -mul;
    }
    e.mul = mul;
    e.add = add;
    e.level = energy_.cutout ? energy_.cutout_level : 0.0f;
    e.channel = formats::material_alpha_mask_channel(mt);
    float tiling[2] = {a.uv_tiling[0], a.uv_tiling[1]};
    animated_layer_field(*model_, std::uint32_t(seq), a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, time_ms, 2, a.uv_tiling, tiling);
    float offset[2] = {a.uv_offset[0], a.uv_offset[1]};
    animated_layer_field(*model_, std::uint32_t(seq), a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, time_ms, 2, a.uv_offset, offset);
    e.tiling[0] = tiling[0];
    e.tiling[1] = tiling[1];
    e.offset[0] = offset[0];
    e.offset[1] = offset[1];
    e.emis = mt.emis_mult;
    std::uint32_t fm = 0;
    float fe = 0.0f, fb = 0.0f, fs = 0.0f;
    if (formats::layer_fresnel(*em, fm, fe, fb, fs)) {
        e.fresnel[0] = fe;
        e.fresnel[1] = fb;
        e.fresnel[2] = fs;
        e.fresnel[3] = float(fm);
    }
    e.on = e.rgb[0] + e.rgb[1] + e.rgb[2] > 0.0f;
    return e;
}

CloakTransitions::Out CloakTransitions::update(std::uint32_t id, CloakView view, double now_ms) {
    if (id >= entries_.size()) entries_.resize(std::size_t(id) + 1);
    Entry& e = entries_[id];
    const bool valid = look_ && look_->valid();
    auto resolve = [&](Entry& x) {
        x.enter_seq = valid ? look_->sequence(x.enter) : -1;
        x.loop_seq = valid ? look_->sequence(x.loop) : -1;
        x.enter_ms = valid ? look_->length_ms(x.enter_seq) : 0.0f;
        x.loop_ms = valid ? look_->length_ms(x.loop_seq) : 0.0f;
        if (x.enter_ms <= 0.0f) x.enter_seq = -1;
    };
    const bool continuing = e.seen && (e.frame == frame_ || e.frame + 1 == frame_);
    if (id >= ever_.size()) ever_.resize(std::size_t(id) + 1, false);
    const bool first_sight = !ever_[id];
    ever_[id] = true;
    if (!continuing) {
        e = Entry{};
        e.view = view;
        std::string enter;
        if (view != CloakView::None && lookup_) lookup_(CloakView::None, view, enter, e.loop);
        static const bool kBirthEnterOld = std::getenv("OMC_CLOAK_BIRTH_ENTER_OLD") != nullptr;
        if (!kBirthEnterOld && play_enter_ && first_sight && view == CloakView::Ally) e.enter = enter;
        e.burst = !e.enter.empty() && view == CloakView::Ally;
        e.start_ms = now_ms;
        resolve(e);
    } else if (e.view != view) {
        std::string enter, loop;
        bool found = lookup_ && lookup_(e.view, view, enter, loop);
        if (!found && view != CloakView::None && lookup_) {
            std::string skip;
            lookup_(CloakView::None, view, skip, loop);
        }
        if (!play_enter_) enter.clear();
        const bool from_none = e.view == CloakView::None;
        const int keep_loop = e.loop_seq;
        const double keep_start = e.start_ms;
        const float keep_enter = e.enter_seq >= 0 ? e.enter_ms : 0.0f;
        e.view = view;
        e.enter = enter;
        e.loop = loop;
        e.burst = from_none && !enter.empty() && (view == CloakView::Ally || view == CloakView::Detected);
        e.start_ms = now_ms;
        resolve(e);
        if (e.enter_seq < 0 && e.loop_seq >= 0 && e.loop_seq == keep_loop && now_ms - keep_start >= keep_enter)
            e.start_ms = keep_start + keep_enter;
    }
    e.seen = true;
    e.frame = frame_;
    Out o;
    const double t = now_ms - e.start_ms;
    static const bool kBurstOld = std::getenv("OMC_CLOAK_BURST_OLD") != nullptr;
    const bool burst = !kBurstOld && e.enter_seq >= 0 && e.burst;
    const double ahead = burst ? kBurstAheadMs : 0.0;
    const double speed = burst ? kBurstSpeed : 1.0;
    const double enter_real = burst ? double(e.enter_ms) / speed - ahead : double(e.enter_ms);
    if (e.enter_seq >= 0 && t < enter_real) {
        o.cloak_fx = true;
        o.entering = true;
        o.seq = e.enter_seq;
        o.time_ms = float(std::max(0.0, (t + ahead) * speed));
    } else if (view != CloakView::None) {
        o.cloak_fx = true;
        if (e.loop_seq >= 0) {
            const double lt = t - (e.enter_seq >= 0 ? enter_real : 0.0);
            o.seq = e.loop_seq;
            o.time_ms = e.loop_ms > 0.0f ? float(std::fmod(std::max(0.0, lt), double(e.loop_ms))) : 0.0f;
        }
    }
    e.entering = o.entering;
    if (o.cloak_fx && valid && o.seq >= 0) o.look = look_->sample(o.seq, o.time_ms);
    if (burst && o.entering && o.look.energy.on) {
        const double f = std::max(0.0, 1.0 - double(o.time_ms) / double(e.enter_ms));
        o.look.energy.emis = float(double(o.look.energy.emis) * (1.0 + (kBurstEmis - 1.0) * f));
        o.look.energy.add = float(double(o.look.energy.add) + kBurstAdd * f);
    }
    return o;
}

}

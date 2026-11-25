#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>

#include "omc/app/overlay_draw.hpp"
#include "omc/ui/layout.hpp"

namespace omc::app {

struct LabelLook {
    bool set = false;
    std::uint8_t r = 255, g = 255, b = 255;
    bool centred = false;
    std::string font;
    int height = 0;
    bool shadow = true;
    int shadow_offset = 0;
};
struct ShadowScope {
    bool saved_off;
    int saved_px;
    ShadowScope(const LabelLook& l, double sc) : saved_off(draw::text_shadow_off()), saved_px(draw::text_shadow_px()) {
        static const bool kOld = std::getenv("OMC_LABEL_SHADOW_OLD") != nullptr;
        if (kOld || !l.set) return;
        draw::text_shadow_off() = !l.shadow;
        draw::text_shadow_px() = std::max(1, int(double(l.shadow_offset) * sc + 0.5));
    }
    ~ShadowScope() {
        draw::text_shadow_off() = saved_off;
        draw::text_shadow_px() = saved_px;
    }
    ShadowScope(const ShadowScope&) = delete;
    ShadowScope& operator=(const ShadowScope&) = delete;
};
struct FaceScope {
    const render::OverlayFont* saved;
    explicit FaceScope(const render::OverlayFont* f) : saved(draw::active_font()) {
        if (f) draw::set_active_font(f);
    }
    ~FaceScope() { draw::set_active_font(saved); }
    FaceScope(const FaceScope&) = delete;
    FaceScope& operator=(const FaceScope&) = delete;
};
LabelLook resolve_label_style(const ui::StyleSet* styles, const std::string& authored, int race);

}

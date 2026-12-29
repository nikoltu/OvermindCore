#include "omc/app/shell_countdown.hpp"

#include <algorithm>
#include <cmath>

#include "omc/app/front_end.hpp"
#include "omc/app/overlay_draw.hpp"

namespace omc::app {

namespace shell {

void paint_countdown(RetailGlue* rg, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, int cx, int cy, int diameter,
                     const std::string& digit) {
    if (!w || !h || out.size() != std::size_t(w) * h * 4 || diameter <= 0) return;
    if (rg && rg->ready()) {
        ui::PaintTarget t;
        t.rgba = &out;
        t.w = w;
        t.h = h;
        static const char* const kRings[] = {"@UI/Glues_Battlenet_DownloadPanel_CircleBg", "@UI/Glues_Battlenet_DownloadPanel_OuterCircle",
                                             "@UI/Glues_Battlenet_DownloadPanel_InnerCircle"};
        for (const char* ref : kRings) {
            const ui::PaintImage im = rg->image(ref);
            if (!im.ok()) continue;
            ui::blit_frame(t, cx - diameter / 2, cy - diameter / 2, cx - diameter / 2 + diameter, cy - diameter / 2 + diameter, im, ui::SliceKind::Stretch, false,
                           1.0f, 255, 255, 255, 1.0f, false);
        }
    }
    const int em = std::max(10, diameter / 2);
    draw::text_em(out, w, h, cx - draw::text_w_em(digit, em, 0.0f) / 2, cy - draw::text_h_em(em) / 2, digit, em, 0.0f, 220, 244, 255);
}

std::string countdown_digit(float left_ms) { return std::to_string(std::max(1, int(std::ceil(left_ms / 1000.0f)))); }

}

void FrontEnd::paint_match_countdown(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!view_w || !view_h) return;
    if (out.size() != std::size_t(view_w) * view_h * 4) out.resize(std::size_t(view_w) * view_h * 4, 0);
    ensure_overlay_font();
    draw::set_active_font(&host_.overlay_font_bold);
    if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
    const int diameter = int(std::lround(float(view_h) * 0.19f));
    shell::paint_countdown(retail_.get(), out, view_w, view_h, int(view_w / 2), int(std::lround(float(view_h) * 0.397f)), diameter,
                           shell::countdown_digit(lobby_.countdown_ms));
    draw::set_active_font(&host_.overlay_font);
}

}

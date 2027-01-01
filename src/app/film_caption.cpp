#include "omc/app/film_caption.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/player_options.hpp"
#include "omc/platform/screen_size.hpp"

namespace omc::app {

namespace {

constexpr const char* kStyle = "@@SubtitlePanel";
constexpr float kViewUnits = 1200.0f;
constexpr float kEdge = 15.0f, kLine = 1.27f;
constexpr std::uint8_t kSpeaker[3] = {0xe8, 0xc0, 0x28};
constexpr float kPanelSide = 20.0f, kPanelBottom = 30.0f;
constexpr float kPictureX = 25.0f, kPictureBottom = 190.0f, kPictureW = 236.0f, kPictureH = 360.0f;

struct FramePiece {
    float u0, v0, u1, v1;
    float x, y, w, h;
};

constexpr float kWide = 1.075f;
constexpr float kTopLeft = -31.5f, kTopRise = 42.0f, kBottomLeft = -28.3f, kBottomRise = 58.0f;
constexpr float kSideRow = 126.0f;

void draw_piece(const ui::PaintImage& img, const FramePiece& p, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    const int x0 = int(std::lround(p.x)), x1 = int(std::lround(p.x + p.w)), y0 = int(std::lround(p.y)), y1 = int(std::lround(p.y + p.h));
    if (x1 <= x0 || y1 <= y0) return;
    const float du = (p.u1 - p.u0) / float(x1 - x0), dv = (p.v1 - p.v0) / float(y1 - y0);
    constexpr int kTaps = 3;
    for (int y = std::max(0, y0); y < std::min(int(h), y1); ++y)
        for (int x = std::max(0, x0); x < std::min(int(w), x1); ++x) {
            float sum[4] = {};
            for (int t = 0; t < kTaps * kTaps; ++t) {
                const float u = p.u0 + (float(x - x0) + (float(t % kTaps) + 0.5f) / float(kTaps)) * du;
                const float v = p.v0 + (float(y - y0) + (float(t / kTaps) + 0.5f) / float(kTaps)) * dv;
                const std::size_t sx = std::size_t(std::clamp(int(u), 0, int(img.w) - 1)), sy = std::size_t(std::clamp(int(v), 0, int(img.h) - 1));
                const std::uint8_t* s = img.rgba->data() + (sy * img.w + sx) * 4;
                for (int c = 0; c < 3; ++c) sum[c] += float(s[c]) * float(s[3]);
                sum[3] += float(s[3]);
            }
            if (sum[3] <= 0.0f) continue;
            draw::blend(out, w, h, x, y, std::uint8_t(sum[0] / sum[3] + 0.5f), std::uint8_t(sum[1] / sum[3] + 0.5f), std::uint8_t(sum[2] / sum[3] + 0.5f),
                        std::uint8_t(sum[3] / float(kTaps * kTaps) + 0.5f));
        }
}

}

static platform::ScreenCover film_cover() {
    static const bool old = std::getenv("OMC_SCENE_COVER_OLD") != nullptr;
    return old ? platform::ScreenCover{} : platform::screen_cover();
}

bool film_caption_old() {
    const char* e = std::getenv("OMC_FILM_CAPTION_OLD");
    return e && *e && *e != '0';
}

void subtitle_need(RetailGlue& glue) {
    glue.need_font(kStyle);
    glue.image("@@UI/SubtitleBorder");
}

void subtitle_box(RetailGlue& glue, const std::vector<std::pair<std::string, std::string>>& lines, const SubtitleSpot& spot, std::vector<std::uint8_t>& out,
                  std::uint32_t w, std::uint32_t h) {
    struct Row {
        std::string text, name;
    };
    const float k = spot.k;
    std::vector<Row> rows;
    float wide = 0.0f;
    for (const auto& [speaker, text] : lines) {
        if (text.empty()) continue;
        std::string name = speaker.empty() ? std::string() : speaker + ": ";
        for (const std::string& l : panel_lines(glue, name + text, kStyle, k, spot.width / k - 2.0f * kEdge)) {
            wide = std::max(wide, glue.text_width(l, kStyle, k));
            rows.push_back({l, name});
            name.clear();
        }
    }
    if (rows.empty() || out.size() < std::size_t(w) * h * 4) return;
    const ui::FontStyle& st = glue.style(kStyle);
    const float line = font_line(glue, st, kLine) * k, edge = kEdge * k;
    const ui::Rect box{spot.x, spot.bottom - 2.0f * edge - line * float(rows.size()), wide * k + 2.0f * edge, line * float(rows.size()) + 2.0f * edge};
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    if (const ui::PaintImage im = glue.image("@@UI/SubtitleBorder"); im.ok())
        ui::blit_border(target, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), im, true, k, 255, 255, 255, 1.0f, false);
    const int x0 = int(box.x + edge), x1 = int(box.x + box.w);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const int y0 = int(box.y + edge + line * float(i)), y1 = int(box.y + edge + line * float(i + 1));
        glue.draw_label(out, w, h, x0, y0, x1, y1, rows[i].text, kStyle, k, ui::FrameLook{}, 1.0f);
        if (rows[i].name.empty()) continue;
        const int em = std::max(1, int(std::lround(float(st.height) * k)));
        const render::OverlayFont* kept = draw::active_font();
        const bool shade = draw::text_shadow_off();
        if (const render::OverlayFont* f = glue.font(st)) draw::set_active_font(f);
        draw::text_shadow_off() = true;
        draw::text_em(out, w, h, x0, (y0 + y1 - draw::text_h_em(em)) / 2, rows[i].name, em, 0.0f, kSpeaker[0], kSpeaker[1], kSpeaker[2]);
        draw::text_shadow_off() = shade;
        draw::set_active_font(kept);
    }
}

SubtitleSeat subtitle_seat(const campaign::MissionScript& script, bool dialog_placed) {
    if (!player_options().subtitles) return SubtitleSeat::Hidden;
    const bool window = script.planet_panel_shown() || script.story_panel_shown() != campaign::StoryPanel::Count;
    if (window && !campaign::native_switch("OMC_WINDOW_SUBTITLE_OLD")) return SubtitleSeat::Hidden;
    return dialog_placed ? SubtitleSeat::Dialog : SubtitleSeat::Screen;
}

SubtitleSpot subtitle_spot(const HudRect& dialog, std::uint32_t view_h) {
    return {float(dialog.x0), float(dialog.y1), float(dialog.x1 - dialog.x0), float(view_h) / kViewUnits};
}

HudRect film_portrait_picture(std::uint32_t view_h) {
    const float k = float(view_h) / kViewUnits;
    const float bottom = float(view_h) - kPictureBottom * k;
    HudRect r;
    r.x0 = int(std::lround(kPictureX * k));
    r.x1 = int(std::lround((kPictureX + kPictureW) * k));
    r.y0 = int(std::lround(bottom - kPictureH * k));
    r.y1 = int(std::lround(bottom));
    return r;
}

void portrait_border_draw(const ui::PaintImage& frame, const ui::Rect& picture, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    if (!frame.ok()) return;
    const float k = float(h) / kViewUnits, t = float(frame.w) / 560.0f, across = picture.w / (kPictureW * k);
    const float x = picture.x, top = picture.y, bottom = picture.y + picture.h;
    const FramePiece head{0.0f, 0.0f, 282.0f * t, kSideRow * t, x + kTopLeft * k * across, top - kTopRise * k, 282.0f * kWide * k * across, kSideRow * k};
    const FramePiece foot{282.0f * t, 0.0f, 560.0f * t, 84.0f * t, x + kBottomLeft * k * across, bottom - kBottomRise * k, 278.0f * kWide * k * across, 84.0f * k};
    const FramePiece side{0.0f, (kSideRow - 1.0f) * t, 282.0f * t, kSideRow * t, head.x, head.y + head.h, head.w, foot.y - head.y - head.h};
    for (const FramePiece& p : {side, head, foot}) draw_piece(frame, p, out, w, h);
}

void film_portrait_draw(const ui::PaintImage& frame, const MissionPortraitImage& image, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    const platform::ScreenCover cover = film_cover();
    const float left = cover.left * float(w), lift = cover.bottom * float(h);
    HudRect in = film_portrait_picture(h);
    in.x0 += int(std::lround(left));
    in.x1 += int(std::lround(left));
    in.y0 -= int(std::lround(lift));
    in.y1 -= int(std::lround(lift));
    if (image.ok()) draw::blit_fit(out, w, h, in.x0, in.y0, in.x1, in.y1, image.rgba.data(), image.w, image.h, draw::Fit::Cover);
    const float k = float(h) / kViewUnits;
    portrait_border_draw(frame, {kPictureX * k + left, float(h) - (kPictureBottom + kPictureH) * k - lift, kPictureW * k, kPictureH * k}, out, w, h);
}

void film_subtitles_draw(RetailGlue& glue, const std::vector<MissionCaption>& captions, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    const platform::ScreenCover cover = film_cover();
    const float k = float(h) / kViewUnits, left = cover.left * float(w);
    std::vector<std::pair<std::string, std::string>> lines;
    for (const MissionCaption& c : captions) lines.emplace_back(c.speaker, c.text);
    subtitle_box(glue, lines, {left + kPanelSide * k, float(h) * (1.0f - cover.bottom) - kPanelBottom * k, float(w) * (1.0f - cover.right) - left - 2.0f * kPanelSide * k, k}, out, w, h);
}

}

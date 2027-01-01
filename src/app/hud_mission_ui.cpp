#include "omc/app/hud_mission_ui.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "omc/app/hud_ui_state.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/data/strings.hpp"

namespace omc::app {

using namespace mission_hud;

int mission_hud_px(std::uint32_t view_h, float ref) { return int(double(ref) * double(view_h) / double(kRefViewHeight) + 0.5); }

bool mission_hud_old() { return hud_switch_set("OMC_MISSION_HUD_OLD"); }

static std::vector<std::string> wrap_text(const std::string& text, int em, int first_w, int rest_w) {
    std::vector<std::string> lines;
    std::string cur;
    auto room = [&] { return lines.empty() ? first_w : rest_w; };
    auto fits = [&](const std::string& s) { return draw::text_w_em(s, em, 0.0f) <= room(); };
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t j = std::min(text.find(' ', i), text.size());
        std::string word = text.substr(i, j - i);
        i = j + 1;
        if (word.empty()) continue;
        if (!cur.empty() && fits(cur + " " + word)) {
            cur += " " + word;
            continue;
        }
        if (!cur.empty()) lines.push_back(std::move(cur));
        cur.clear();
        if (!fits(word) && lines.empty() && first_w < rest_w) lines.emplace_back();
        while (!fits(word)) {
            std::size_t cut = 0;
            for (std::size_t k = 1; k <= word.size(); ++k) {
                if (k < word.size() && (static_cast<unsigned char>(word[k]) & 0xC0) == 0x80) continue;
                if (cut && !fits(word.substr(0, k))) break;
                cut = k;
            }
            if (cut >= word.size()) break;
            lines.push_back(word.substr(0, cut));
            word.erase(0, cut);
        }
        cur = word;
    }
    if (!cur.empty()) lines.push_back(std::move(cur));
    return lines;
}

static std::vector<std::size_t> objectives_that_fit(const std::vector<MissionObjective>& rows, const std::vector<std::vector<std::string>>& names,
                                                    float bottom) {
    std::vector<std::size_t> kept;
    for (std::size_t i = 0; i < rows.size(); ++i) kept.push_back(i);
    auto fits = [&] {
        std::size_t lines = kept.size() < rows.size() ? 1 : 0;
        int groups = 0;
        for (const bool primary : {true, false}) {
            const std::size_t before = lines;
            for (std::size_t i : kept)
                if (rows[i].primary == primary) lines += names[i].size();
            if (lines == before) continue;
            ++lines;
            ++groups;
        }
        return kObjectivesY + float(lines) * kObjectivesLineStep - (kObjectivesLineStep - kObjectiveTextSize) +
                   float(std::max(0, groups - 1)) * kObjectivesGroupGap <= bottom;
    };
    while (kept.size() > 1 && !fits()) {
        auto drop = std::find_if(kept.begin(), kept.end(), [&](std::size_t i) { return rows[i].state == 2 || rows[i].state == 3; });
        if (drop == kept.end()) {
            const auto bonus = std::find_if(kept.rbegin(), kept.rend(), [&](std::size_t i) { return !rows[i].primary; });
            drop = bonus == kept.rend() ? kept.end() - 1 : bonus.base() - 1;
        }
        kept.erase(drop);
    }
    return kept;
}

std::vector<ObjectiveLine> objective_layout(const std::vector<MissionObjective>& rows, std::uint32_t view_h, int left) {
    const bool old = mission_hud_old();
    const int em = std::max(8, mission_hud_px(view_h, kObjectiveTextSize)), width = mission_hud_px(view_h, kObjectiveTextW);
    const float bottom = kPortraitTop - kObjectivesPortraitGap;
    std::vector<std::vector<std::string>> names;
    std::vector<std::size_t> kept;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        kept.push_back(i);
        names.push_back(old ? std::vector<std::string>{rows[i].text} : wrap_text(rows[i].text, em, width, width));
        if (names.back().empty()) names.back().emplace_back();
    }
    if (!old) kept = objectives_that_fit(rows, names, bottom);
    std::vector<ObjectiveLine> lines;
    float y = kObjectivesY;
    for (const bool primary : {true, false}) {
        bool open = false;
        for (std::size_t i : kept) {
            if (rows[i].primary != primary) continue;
            if (!open) {
                if (!lines.empty()) y += kObjectivesGroupGap;
                ObjectiveLine head;
                head.heading = true;
                head.primary = primary;
                head.text_x = mission_hud_px(view_h, kObjectivesX);
                head.text_y = mission_hud_px(view_h, y);
                lines.push_back(head);
                y += kObjectivesLineStep;
                open = true;
            }
            for (std::size_t k = 0; k < names[i].size(); ++k) {
                if (!old && k > 0 && y + kObjectiveTextSize > bottom) break;
                ObjectiveLine l;
                l.primary = primary;
                l.row = i;
                l.text = names[i][k];
                l.first = k == 0;
                l.text_x = mission_hud_px(view_h, kObjectiveTextX);
                l.text_y = mission_hud_px(view_h, y);
                if (l.first) {
                    const int side = std::max(5, mission_hud_px(view_h, kObjectiveBoxSize));
                    l.box.x0 = mission_hud_px(view_h, kObjectiveBoxX);
                    l.box.y0 = mission_hud_px(view_h, y + kObjectiveBoxDy);
                    l.box.x1 = l.box.x0 + side;
                    l.box.y1 = l.box.y0 + side;
                }
                lines.push_back(l);
                y += kObjectivesLineStep;
            }
        }
    }
    if (kept.size() < rows.size() && y + kObjectiveTextSize <= bottom) {
        ObjectiveLine more;
        more.first = false;
        more.hidden = rows.size() - kept.size();
        more.text = "+" + std::to_string(more.hidden);
        more.text_x = mission_hud_px(view_h, kObjectiveTextX);
        more.text_y = mission_hud_px(view_h, y);
        lines.push_back(more);
    }
    for (ObjectiveLine& l : lines) {
        l.text_x += left;
        l.box.x0 += left;
        l.box.x1 += left;
    }
    return lines;
}

std::string objective_heading(const data::StringTable* strings, bool primary) {
    if (strings)
        for (const char* key : primary ? kMainHeadingKeys : kBonusHeadingKeys)
            if (const std::string* s = strings->find(key); s && !s->empty()) return *s;
    return primary ? kMainHeading : kBonusHeading;
}

void objectives_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h,
                     const std::vector<MissionObjective>& rows, const data::StringTable* strings, int left) {
    const int em = std::max(8, mission_hud_px(view_h, kObjectiveTextSize));
    const int edge = std::max(1, mission_hud_px(view_h, kObjectiveBoxLine));
    for (const ObjectiveLine& l : objective_layout(rows, view_h, left)) {
        if (l.heading) {
            draw::text_em(out, view_w, view_h, l.text_x, l.text_y, objective_heading(strings, l.primary), em, 0.0f, kHeadingRgb[0],
                          kHeadingRgb[1], kHeadingRgb[2]);
            continue;
        }
        if (l.hidden) {
            draw::text_em(out, view_w, view_h, l.text_x, l.text_y, l.text, em, 0.0f, kRowRgb[0], kRowRgb[1], kRowRgb[2]);
            continue;
        }
        const MissionObjective& o = rows[l.row];
        const bool failed = o.state == 3;
        const std::uint8_t* mark = failed ? kFailedRgb : kCheckRgb;
        const std::uint8_t* text = failed ? kFailedRgb : kRowRgb;
        if (!l.first) {
            draw::text_em(out, view_w, view_h, l.text_x, l.text_y, l.text, em, 0.0f, text[0], text[1], text[2]);
            continue;
        }
        if (o.state == 2) {
            draw::fill(out, view_w, view_h, l.box.x0, l.box.y0, l.box.x1, l.box.y1, mark[0], mark[1], mark[2], 255);
        } else {
            for (int i = 0; i < edge; ++i)
                draw::box(out, view_w, view_h, l.box.x0 + i, l.box.y0 + i, l.box.x1 - i, l.box.y1 - i, mark[0], mark[1], mark[2]);
        }
        if (failed) {
            const int mid = (l.box.y0 + l.box.y1 - edge) / 2;
            draw::fill(out, view_w, view_h, l.box.x0 + 2 * edge, mid, l.box.x1 - 2 * edge, mid + edge, mark[0], mark[1], mark[2], 255);
        }
        draw::text_em(out, view_w, view_h, l.text_x, l.text_y, l.text, em, 0.0f, text[0], text[1], text[2]);
    }
}

HudRect mission_portrait_rect(std::uint32_t view_h, int left) {
    HudRect r;
    r.x0 = left + mission_hud_px(view_h, kPortraitX);
    r.y0 = mission_hud_px(view_h, kPortraitTop);
    r.x1 = left + mission_hud_px(view_h, kPortraitX + kPortraitW);
    r.y1 = mission_hud_px(view_h, kPortraitTop + kPortraitH);
    return r;
}

HudRect mission_portrait_picture(std::uint32_t view_h, const HudRect& frame) {
    HudRect r;
    r.x0 = frame.x0 + mission_hud_px(view_h, kPortraitPictureX - kPortraitX);
    r.y0 = frame.y0 + mission_hud_px(view_h, kPortraitPictureTop - kPortraitTop);
    r.x1 = r.x0 + mission_hud_px(view_h, kPortraitPictureW);
    r.y1 = r.y0 + mission_hud_px(view_h, kPortraitPictureH);
    return r;
}

HudRect mission_portrait_rect_above(std::uint32_t view_h, int caption_top) {
    HudRect r = mission_portrait_rect(view_h);
    const int h = r.h();
    r.y1 = caption_top - mission_hud_px(view_h, kPortraitCaptionGap);
    r.y0 = r.y1 - h;
    return r;
}

void mission_portrait_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& r,
                           const MissionPortraitImage& image) {
    const HudRect in = mission_portrait_picture(view_h, r);
    if (in.w() <= 0 || in.h() <= 0) return;
    draw::fill(out, view_w, view_h, r.x0, r.y0, r.x1, r.y1, kFrameOuterRgb[0], kFrameOuterRgb[1], kFrameOuterRgb[2], 255);
    draw::fill(out, view_w, view_h, r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1, kFrameSteelRgb[0], kFrameSteelRgb[1], kFrameSteelRgb[2], 255);
    draw::fill(out, view_w, view_h, in.x0 - 1, in.y0 - 1, in.x1 + 1, in.y1 + 1, kFrameOuterRgb[0], kFrameOuterRgb[1], kFrameOuterRgb[2], 255);
    draw::fill(out, view_w, view_h, in.x0, in.y0, in.x1, in.y1, kFrameInsideRgb[0], kFrameInsideRgb[1], kFrameInsideRgb[2], 255);
    if (image.ok())
        draw::blit_fit(out, view_w, view_h, in.x0, in.y0, in.x1, in.y1, image.rgba.data(), image.w, image.h, draw::Fit::Cover);
    const int step = std::max(2, mission_hud_px(view_h, kPortraitScanStep));
    const int line = std::max(1, mission_hud_px(view_h, kPortraitScanLine));
    for (int y = in.y0; y < in.y1; y += step)
        draw::fill_a(out, view_w, view_h, in.x0, y, in.x1, std::min(y + line, in.y1), kScanRgb[0], kScanRgb[1], kScanRgb[2], kScanAlpha);
}

std::vector<SubtitleLine> subtitle_layout(const std::vector<MissionCaption>& captions, int x0, int x1, int bottom, std::uint32_t view_h) {
    const int em = std::max(8, mission_hud_px(view_h, kSubtitleTextSize));
    std::vector<SubtitleLine> lines;
    for (const MissionCaption& c : captions) {
        if (c.text.empty()) continue;
        SubtitleLine cur;
        cur.speaker = c.speaker;
        cur.x = cur.text_x = x0;
        if (!c.speaker.empty()) cur.text_x += draw::text_w_em(c.speaker + " ", em, 0.0f);
        for (std::size_t i = 0; i < c.text.size();) {
            const std::size_t j = std::min(c.text.find(' ', i), c.text.size());
            const std::string word = c.text.substr(i, j - i);
            const std::string next = cur.text.empty() ? word : cur.text + " " + word;
            if (!cur.text.empty() && cur.text_x + draw::text_w_em(next, em, 0.0f) > x1) {
                lines.push_back(cur);
                cur = SubtitleLine{};
                cur.x = cur.text_x = x0;
                cur.text = word;
            } else {
                cur.text = next;
            }
            i = j + 1;
        }
        lines.push_back(cur);
    }
    if (lines.size() > std::size_t(kSubtitleMaxLines)) lines.erase(lines.begin(), lines.end() - kSubtitleMaxLines);
    for (std::size_t i = 0; i < lines.size(); ++i)
        lines[i].y = bottom - mission_hud_px(view_h, kSubtitleLineStep * float(lines.size() - i));
    return lines;
}

std::vector<SubtitleLine> subtitle_stack(const std::vector<MissionCaption>& captions, std::uint32_t view_w, std::uint32_t view_h) {
    const int em = std::max(8, mission_hud_px(view_h, kSubtitleTextSize));
    const int x0 = std::max(0, int(view_w) / 2 - mission_hud_px(view_h, kSubtitleLeftOfCentre));
    const int width = std::min(mission_hud_px(view_h, kSubtitleMaxW), int(view_w) - x0);
    std::vector<const MissionCaption*> seen;
    for (const MissionCaption& c : captions)
        if (!c.text.empty()) seen.push_back(&c);
    if (seen.size() > std::size_t(kSubtitleMaxSpeakers)) seen.erase(seen.begin(), seen.end() - kSubtitleMaxSpeakers);
    std::vector<SubtitleLine> lines;
    for (const MissionCaption* c : seen) {
        const int name = c->speaker.empty() ? 0 : draw::text_w_em(c->speaker + " ", em, 0.0f);
        const std::vector<std::string> parts = wrap_text(c->text, em, width - name, width);
        for (std::size_t k = 0; k < parts.size(); ++k) {
            SubtitleLine l;
            if (k == 0) l.speaker = c->speaker;
            l.text = parts[k];
            l.x = x0;
            l.text_x = k == 0 ? x0 + name : x0;
            lines.push_back(l);
        }
    }
    for (std::size_t i = 0; i < lines.size(); ++i)
        lines[i].y = mission_hud_px(view_h, kSubtitleLowestY - kSubtitleStackStep * float(lines.size() - 1 - i)) - draw::text_h_em(em) / 2;
    return lines;
}

static void subtitle_text(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, int x, int y, const std::string& s, int em,
                          const std::uint8_t* rgb, bool outline) {
    if (outline) {
        const bool shadow = draw::text_shadow_off();
        draw::text_shadow_off() = true;
        for (const auto& [dx, dy] : {std::pair<int, int>{-1, 0}, {1, 0}, {0, -1}, {0, 1}})
            draw::text_em(out, view_w, view_h, x + dx, y + dy, s, em, 0.0f, kOutlineRgb[0], kOutlineRgb[1], kOutlineRgb[2]);
        draw::text_em(out, view_w, view_h, x, y, s, em, 0.0f, rgb[0], rgb[1], rgb[2]);
        draw::text_shadow_off() = shadow;
        return;
    }
    draw::text_em(out, view_w, view_h, x, y, s, em, 0.0f, rgb[0], rgb[1], rgb[2]);
}

void subtitles_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<SubtitleLine>& lines,
                    bool outline) {
    const int em = std::max(8, mission_hud_px(view_h, kSubtitleTextSize));
    for (const SubtitleLine& l : lines) {
        if (!l.speaker.empty()) subtitle_text(out, view_w, view_h, l.x, l.y, l.speaker, em, kSpeakerRgb, outline);
        subtitle_text(out, view_w, view_h, l.text_x, l.y, l.text, em, kSubtitleRgb, outline);
    }
}

void objective_mark_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& clip, int cx, int cy,
                         const MissionMark& mark) {
    const float k = float(view_h) / kRefViewHeight * mark.scale;
    const float radius = 0.5f * kMarkSize * k, half = std::max(0.5f, 0.5f * kMarkLine * k), tick = kMarkTick * k;
    if (!(radius >= 1.0f)) return;
    const float ring = radius - half, inner = radius - tick;
    const int x0 = std::max({clip.x0, 0, cx - int(radius) - 1}), x1 = std::min({clip.x1, int(view_w), cx + int(radius) + 2});
    const int y0 = std::max({clip.y0, 0, cy - int(radius) - 1}), y1 = std::min({clip.y1, int(view_h), cy + int(radius) + 2});
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const float dx = float(x - cx), dy = float(y - cy), d = std::sqrt(dx * dx + dy * dy);
            float cover = half + 0.5f - std::fabs(d - ring);
            const float across = std::min(std::fabs(dx), std::fabs(dy));
            if (d >= inner && d <= ring) cover = std::max(cover, half + 0.5f - across);
            if (cover <= 0.0f) continue;
            draw::blend(out, view_w, view_h, x, y, mark.r, mark.g, mark.b, std::uint8_t(std::min(1.0f, cover) * 255.0f + 0.5f));
        }
}

void minimap_marks_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& minimap,
                        const MinimapExtent& extent, const std::vector<MissionMark>& marks) {
    for (const MissionMark& m : marks) {
        int cx = 0, cy = 0;
        hud_minimap_world_to_pixel(minimap, extent, m.x, m.y, cx, cy);
        objective_mark_draw(out, view_w, view_h, minimap, cx, cy, m);
    }
}

}

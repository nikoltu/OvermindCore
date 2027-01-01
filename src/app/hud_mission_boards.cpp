#include "omc/app/hud_mission_boards.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

using namespace mission_hud;
using campaign::BoardPart;
using campaign::ScriptBoard;
using campaign::ScriptBoardLook;

namespace {

MissionBoardRgb rgb_of(std::int64_t color, const MissionBoardRgb& otherwise) {
    if (!(color >> 60)) return otherwise;
    auto part = [color](int shift) { return std::uint8_t(std::min<std::int64_t>(255, (((color >> shift) & 0x3FFF) * 255 + 5000) / 10000)); };
    return {part(42), part(28), part(14)};
}

MissionBoardCell cell_of(const ScriptBoard& b, int col, int row) {
    MissionBoardCell cell;
    cell.column = col;
    cell.wide = col == campaign::kBoardGroupColumn;
    cell.color = kBoardTextColor;
    if (const auto t = b.text.find({col, row}); t != b.text.end()) cell.text = strip_text_markup(t->second);
    const auto it = b.looks.find({col, row});
    if (it == b.looks.end()) return cell;
    const ScriptBoardLook& l = it->second;
    cell.icon_left = l.icon_left;
    cell.icon_right = l.icon_right;
    cell.align = l.align;
    cell.font_size = l.font_size;
    cell.color = rgb_of(l.text_color, kBoardTextColor);
    cell.bar = l.bar;
    if (l.bar && l.bar_max > l.bar_min)
        cell.bar_fraction = std::clamp(float(double(l.bar_value - l.bar_min) / double(l.bar_max - l.bar_min)), 0.0f, 1.0f);
    cell.bar_color = rgb_of(l.bar_colors.empty() ? 0 : l.bar_colors.begin()->second, kBoardBarColor);
    return cell;
}

bool seen(const MissionBoardCell& c) { return c.bar || !c.text.empty() || !c.icon_left.empty() || !c.icon_right.empty(); }

MissionBoard board_of(const ScriptBoard& b, int player) {
    MissionBoard out;
    for (const auto& [col, width] : b.column_widths) out.column_widths[col] = width;
    if (b.has(BoardPart::Title, player) && !b.name.empty()) {
        MissionBoardCell title;
        title.text = strip_text_markup(b.name);
        title.color = rgb_of(b.name_color, kBoardTitleColor);
        title.wide = true;
        out.rows.push_back({MissionBoardRowKind::Title, {title}});
    }
    if (b.has(BoardPart::Minimized, player)) return out;
    std::map<int, std::set<int>> used;
    for (const auto& [at, text] : b.text) used[at.second].insert(at.first);
    for (const auto& [at, look] : b.looks) used[at.second].insert(at.first);
    auto add = [&](MissionBoardRowKind kind, int row, bool group) {
        const auto cols = used.find(row);
        if (cols == used.end()) return;
        MissionBoardRow r{kind, {}};
        for (const int col : cols->second)
            if (group ? col == campaign::kBoardGroupColumn : col >= 1)
                if (MissionBoardCell c = cell_of(b, col, row); seen(c)) r.cells.push_back(std::move(c));
        if (!r.cells.empty()) out.rows.push_back(std::move(r));
    };
    if (b.has(BoardPart::Header, player)) add(MissionBoardRowKind::Header, campaign::kBoardHeaderRow, false);
    auto group_of = [&](int row) {
        const auto it = b.row_groups.find(row);
        return it == b.row_groups.end() || it->second < 1 || it->second > b.groups ? 0 : int(it->second);
    };
    std::map<int, std::vector<int>> rows;
    for (const auto& [row, cols] : used) {
        if (row >= 1) rows[group_of(row)].push_back(row);
        if (row >= 1 && row <= b.groups && cols.count(campaign::kBoardGroupColumn)) rows[row];
    }
    for (const auto& [group, members] : rows) {
        if (group > 0) add(MissionBoardRowKind::Group, group, true);
        for (const int row : members) add(MissionBoardRowKind::Row, row, false);
    }
    return out;
}

struct CellSize {
    int em = 0, text = 0, icons = 0, width = 0;
};

CellSize size_of(const MissionBoardCell& c, std::uint32_t view_h) {
    CellSize s;
    const float px = c.font_size > 0 ? float(c.font_size) * float(view_h) / kBoardSizeUnits : float(mission_hud_px(view_h, kObjectiveTextSize));
    s.em = std::max(8, int(px + 0.5f));
    s.text = c.text.empty() ? 0 : draw::text_w_em(c.text, s.em, 0.0f);
    const int icon = s.em + mission_hud_px(view_h, kBoardIconGap);
    s.icons = (c.icon_left.empty() ? 0 : icon) + (c.icon_right.empty() ? 0 : icon);
    s.width = std::max(s.text + s.icons, c.bar ? mission_hud_px(view_h, kBoardBarW) : 0);
    return s;
}

MissionBoardItem item_of(const MissionBoardCell& c, const HudRect& r, std::uint32_t view_h) {
    const CellSize s = size_of(c, view_h);
    MissionBoardItem item;
    item.text = c.text;
    item.em = s.em;
    item.color = c.color;
    if (c.bar) {
        const int edge = std::max(1, mission_hud_px(view_h, 1.0f));
        item.bar = {r.x0, r.y0 + edge, r.x1, r.y1 - edge};
        item.bar_fill = item.bar;
        item.bar_fill.x1 = item.bar.x0 + int(float(item.bar.w()) * c.bar_fraction + 0.5f);
        item.bar_color = c.bar_color;
    }
    const int spare = std::max(0, r.w() - s.text - s.icons), gap = mission_hud_px(view_h, kBoardIconGap);
    const int y = r.y0 + (r.h() - s.em) / 2;
    int x = r.x0 + (c.align == 0 ? 0 : c.align == 1 ? spare : spare / 2);
    if (!c.icon_left.empty()) {
        item.icons.push_back({c.icon_left, {x, y, x + s.em, y + s.em}});
        x += s.em + gap;
    }
    item.text_x = x;
    item.text_y = r.y0 + (r.h() - draw::text_h_em(s.em)) / 2;
    x += s.text;
    if (!c.icon_right.empty()) item.icons.push_back({c.icon_right, {x + gap, y, x + gap + s.em, y + s.em}});
    return item;
}

}

namespace {

std::vector<MissionBoardPanel> boards_at(const std::vector<MissionBoard>& boards, std::uint32_t view_w, std::uint32_t view_h, int covered);

void move_panel(MissionBoardPanel& p, int dx, int dy) {
    const auto move = [dx, dy](HudRect& r) {
        r.x0 += dx;
        r.x1 += dx;
        r.y0 += dy;
        r.y1 += dy;
    };
    move(p.rect);
    for (MissionBoardItem& i : p.items) {
        i.text_x += dx;
        i.text_y += dy;
        move(i.bar);
        move(i.bar_fill);
        for (MissionBoardIcon& icon : i.icons) move(icon.rect);
    }
}

void keep_free(std::vector<MissionBoardPanel>& panels, const std::vector<HudRect>& taken, int gap, int bottom) {
    int down = 0;
    for (MissionBoardPanel& p : panels) {
        move_panel(p, 0, down);
        const HudRect first = p.rect;
        int edge = first.x1;
        for (std::size_t tries = 0; tries <= taken.size(); ++tries)
            for (const HudRect& t : taken) {
                if (p.rect.x0 >= t.x1 || t.x0 >= p.rect.x1 || p.rect.y0 >= t.y1 || t.y0 >= p.rect.y1) continue;
                edge = std::min(edge, t.x0 - gap);
                move_panel(p, 0, t.y1 + gap - p.rect.y0);
            }
        if (p.rect.y1 > bottom) {
            const int left = first.x0 - (first.x1 - edge) >= 0 ? edge - first.x1 : 0;
            move_panel(p, left, first.y0 - p.rect.y0);
        }
        down += p.rect.y0 - first.y0;
    }
}

}

bool mission_boards_old() { return campaign::native_switch("OMC_MISSION_BOARDS_OLD"); }

std::vector<MissionBoard> mission_boards_of(const campaign::MissionScript& ms, int script_player) {
    std::vector<MissionBoard> out;
    for (const auto& [id, w] : ms.data_state().timer_windows) {
        double seconds = 0.0;
        if (!(w.players & campaign::player_bit(script_player)) || !w.timer) continue;
        campaign::timer_window_seconds(ms.runtime().vm(), w, seconds);
        MissionBoardRow row{MissionBoardRowKind::Timer, {}};
        MissionBoardCell title, clock;
        title.text = strip_text_markup(w.title);
        title.color = clock.color = kBoardTextColor;
        clock.text = campaign::timer_window_clock(seconds);
        clock.column = 2;
        clock.align = 1;
        if (!title.text.empty()) row.cells.push_back(std::move(title));
        row.cells.push_back(std::move(clock));
        out.push_back({{std::move(row)}, {}});
    }
    for (const auto& [id, b] : ms.data_state().boards) {
        if (!(b.players & campaign::player_bit(script_player))) continue;
        if (MissionBoard board = board_of(b, script_player); !board.rows.empty()) out.push_back(std::move(board));
    }
    return out;
}

std::vector<MissionBoardPanel> mission_board_layout(const std::vector<MissionBoard>& boards, std::uint32_t view_w, std::uint32_t view_h,
                                                    const MissionBoardRoom& room) {
    if (campaign::native_switch("OMC_BOARD_ROOM_OLD")) return boards_at(boards, view_w, view_h, 0);
    const int bottom = int(view_h) - room.bottom - mission_hud_px(view_h, kBoardsGap);
    float size = room.size;
    std::vector<MissionBoardPanel> out;
    for (int tries = 0; tries < 6; ++tries) {
        out = boards_at(boards, view_w, std::uint32_t(float(view_h) * size + 0.5f), room.right);
        float fits = 1.0f;
        for (const MissionBoardPanel& p : out) {
            if (p.rect.y1 > bottom) fits = std::min(fits, float(bottom) / float(p.rect.y1));
            if (p.rect.x0 < 0) fits = std::min(fits, float(p.rect.x1) / float(p.rect.x1 - p.rect.x0));
        }
        if (fits >= 1.0f) break;
        size *= fits * 0.98f;
    }
    keep_free(out, room.taken, mission_hud_px(view_h, kBoardsGap), bottom);
    return out;
}

namespace {

std::vector<MissionBoardPanel> boards_at(const std::vector<MissionBoard>& boards, std::uint32_t view_w, std::uint32_t view_h, int covered) {
    std::vector<MissionBoardPanel> out;
    const int pad = mission_hud_px(view_h, kBoardPad), gap = mission_hud_px(view_h, kBoardCellGap), step = mission_hud_px(view_h, kBoardsLineStep);
    const int right = int(view_w) - covered - mission_hud_px(view_h, kBoardsRight);
    int y = mission_hud_px(view_h, kBoardsTop);
    for (const MissionBoard& b : boards) {
        std::map<int, int> widths;
        int wide = 0;
        for (const MissionBoardRow& row : b.rows)
            for (const MissionBoardCell& c : row.cells) {
                const int w = size_of(c, view_h).width;
                if (c.wide) wide = std::max(wide, w);
                else widths[c.column] = std::max(widths[c.column], w);
            }
        int total = 0;
        for (auto& [col, w] : widths) {
            if (const auto set = b.column_widths.find(col); set != b.column_widths.end())
                w = std::max(w, int(std::min(float(view_w), float(set->second) * float(view_h) / kBoardSizeUnits) + 0.5f));
            total += w + (total ? gap : 0);
        }
        if (!widths.empty() && wide > total) widths.rbegin()->second += wide - total;
        total = std::max(total, wide);
        MissionBoardPanel panel;
        panel.rect = {right - total - 2 * pad, y, right, y};
        int row_y = y + pad;
        for (const MissionBoardRow& row : b.rows) {
            int tall = step;
            for (const MissionBoardCell& c : row.cells) tall = std::max(tall, size_of(c, view_h).em + step - mission_hud_px(view_h, kObjectiveTextSize));
            std::map<int, const MissionBoardCell*> by_col;
            for (const MissionBoardCell& c : row.cells) {
                if (c.wide) panel.items.push_back(item_of(c, {panel.rect.x0 + pad, row_y, right - pad, row_y + tall}, view_h));
                else by_col[c.column] = &c;
            }
            int x = panel.rect.x0 + pad;
            for (const auto& [col, w] : widths) {
                if (const auto it = by_col.find(col); it != by_col.end())
                    panel.items.push_back(item_of(*it->second, {x, row_y, x + w, row_y + tall}, view_h));
                x += w + gap;
            }
            row_y += tall;
        }
        panel.rect.y1 = row_y + pad;
        y = panel.rect.y1 + mission_hud_px(view_h, kBoardsGap);
        out.push_back(std::move(panel));
    }
    return out;
}

}

void mission_boards_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<MissionBoardPanel>& panels,
                         const MissionBoardImages& images) {
    for (const MissionBoardPanel& p : panels) {
        draw::fill_a(out, view_w, view_h, p.rect.x0, p.rect.y0, p.rect.x1, p.rect.y1, kBoardBackRgb[0], kBoardBackRgb[1], kBoardBackRgb[2], kBoardBackAlpha);
        for (const MissionBoardItem& i : p.items) {
            if (i.bar.w() > 0) {
                draw::fill(out, view_w, view_h, i.bar.x0, i.bar.y0, i.bar.x1, i.bar.y1, kBarBackRgb[0], kBarBackRgb[1], kBarBackRgb[2], 255);
                draw::fill(out, view_w, view_h, i.bar_fill.x0, i.bar_fill.y0, i.bar_fill.x1, i.bar_fill.y1, i.bar_color.r, i.bar_color.g, i.bar_color.b, 255);
            }
            for (const MissionBoardIcon& icon : i.icons)
                if (const ui::PaintImage image = images ? images(icon.path) : ui::PaintImage{}; image.ok())
                    draw::blit_fit(out, view_w, view_h, icon.rect.x0, icon.rect.y0, icon.rect.x1, icon.rect.y1, image.rgba->data(), image.w, image.h);
            if (!i.text.empty()) draw::text_em(out, view_w, view_h, i.text_x, i.text_y, i.text, i.em, 0.0f, i.color.r, i.color.g, i.color.b);
        }
    }
}

}

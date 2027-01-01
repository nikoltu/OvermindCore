#include "omc/campaign/mission_data_state.hpp"

namespace omc::campaign {

namespace {

void save_numbers(script::StateWriter& w, const std::map<std::int32_t, std::int32_t>& m) {
    w.count(m.size());
    for (const auto& [k, v] : m) {
        w.i32(k);
        w.i32(v);
    }
}

void load_numbers(script::StateReader& r, std::map<std::int32_t, std::int32_t>& m) {
    const std::size_t n = r.count(8);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int32_t k = r.i32();
        m[k] = r.i32();
    }
}

void save_look(script::StateWriter& w, const ScriptBoardLook& l) {
    w.i64(l.text_color);
    w.i32(l.font_size);
    w.i32(l.align);
    w.text(l.icon_left);
    w.text(l.icon_right);
    w.flag(l.bar);
    w.i64(l.bar_min);
    w.i64(l.bar_max);
    w.i64(l.bar_value);
    w.count(l.bar_colors.size());
    for (const auto& [step, color] : l.bar_colors) {
        w.i32(step);
        w.i64(color);
    }
}

void load_look(script::StateReader& r, ScriptBoardLook& l) {
    l.text_color = r.i64();
    l.font_size = r.i32();
    l.align = r.i32();
    l.icon_left = r.text();
    l.icon_right = r.text();
    l.bar = r.flag();
    l.bar_min = r.i64();
    l.bar_max = r.i64();
    l.bar_value = r.i64();
    const std::size_t n = r.count(12);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int32_t step = r.i32();
        l.bar_colors[step] = r.i64();
    }
}

void save_looks(script::StateWriter& w, const MissionDataState& s) {
    for (const auto& [id, b] : s.boards) {
        for (const PlayerMask p : b.parts) w.u32(p);
        w.i64(b.name_color);
        w.i32(b.groups);
        save_numbers(w, b.column_widths);
        save_numbers(w, b.row_groups);
        w.count(b.looks.size());
        for (const auto& [cell, l] : b.looks) {
            w.i32(cell.first);
            w.i32(cell.second);
            save_look(w, l);
        }
    }
    for (const auto& [id, t] : s.timer_windows) {
        w.u32(t.players);
        w.i32(t.style);
        w.text(t.format);
        w.count(t.colors.size());
        for (const auto& [type, c] : t.colors) {
            w.i32(type);
            w.i64(c.first);
            w.i64(c.second);
        }
    }
}

void load_looks(script::StateReader& r, MissionDataState& s) {
    for (auto& [id, b] : s.boards) {
        for (PlayerMask& p : b.parts) p = r.u32();
        b.name_color = r.i64();
        b.groups = r.i32();
        load_numbers(r, b.column_widths);
        load_numbers(r, b.row_groups);
        const std::size_t n = r.count(8);
        for (std::size_t i = 0; i < n && r.ok(); ++i) {
            const std::int32_t c = r.i32(), row = r.i32();
            load_look(r, b.looks[{c, row}]);
        }
    }
    for (auto& [id, t] : s.timer_windows) {
        t.players = r.u32();
        t.style = r.i32();
        t.format = r.text();
        const std::size_t n = r.count(20);
        for (std::size_t i = 0; i < n && r.ok(); ++i) {
            const std::int32_t type = r.i32();
            const std::int64_t color = r.i64();
            t.colors[type] = {color, r.i64()};
        }
    }
}

}

void MissionDataState::save(script::StateWriter& w) const {
    w.count(catalog_values.size());
    for (const auto& [k, v] : catalog_values) {
        w.text(k);
        w.text(v);
    }
    w.count(boards.size());
    for (const auto& [id, b] : boards) {
        w.i32(id);
        w.i32(b.cols);
        w.i32(b.rows);
        w.text(b.name);
        w.u32(b.players);
        w.count(b.text.size());
        for (const auto& [cell, t] : b.text) {
            w.i32(cell.first);
            w.i32(cell.second);
            w.text(t);
        }
    }
    w.count(timer_windows.size());
    for (const auto& [id, t] : timer_windows) {
        w.i32(id);
        w.i64(t.timer);
        w.text(t.title);
        w.flag(t.shown);
        w.flag(t.elapsed);
    }
    w.i32(next_board);
    w.i32(last_board);
    w.i32(next_window);
    w.i32(last_window);
    save_looks(w, *this);
}

bool MissionDataState::restore(script::StateReader& r) {
    MissionDataState s;
    std::size_t n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::string k = r.text();
        s.catalog_values[k] = r.text();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int32_t id = r.i32();
        ScriptBoard& b = s.boards[id];
        b.cols = r.i32();
        b.rows = r.i32();
        b.name = r.text();
        b.players = r.u32();
        const std::size_t cells = r.count(1);
        for (std::size_t k = 0; k < cells && r.ok(); ++k) {
            const std::int32_t c = r.i32(), row = r.i32();
            b.text[{c, row}] = r.text();
        }
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int32_t id = r.i32();
        ScriptTimerWindow& t = s.timer_windows[id];
        t.timer = r.i64();
        t.title = r.text();
        t.shown = r.flag();
        t.elapsed = r.flag();
        t.players = t.shown ? kEveryPlayer : 0;
    }
    s.next_board = r.i32();
    s.last_board = r.i32();
    s.next_window = r.i32();
    s.last_window = r.i32();
    if (r.ok() && !r.at_end()) load_looks(r, s);
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}

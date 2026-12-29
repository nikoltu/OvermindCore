#include "omc/campaign/mission_data_state.hpp"

namespace omc::campaign {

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
    }
    s.next_board = r.i32();
    s.last_board = r.i32();
    s.next_window = r.i32();
    s.last_window = r.i32();
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}

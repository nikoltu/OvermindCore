#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/sim/script_access.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/rules/player_catalog.hpp"
#include "omc/rules/script_writes.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kPlayerAny = 16;
constexpr const char* kCatalogs[] = {"Abil",   "Actor",    "ActorSupport", "Alert",   "ArmyCategory", "ArmyUnit",  "ArmyUpgrade", "AttachMethod",
                                     "Beam",   "Behavior", "Button",       "Camera",  "Character",    "Cliff",     "Cursor",      "Effect",
                                     "Footprint", "Game",  "Item",         "ItemClass", "Light",      "Loot",      "Model",       "Mover",
                                     "Race",   "Requirement", "Reward",    "Skin",    "Sound",        "Terrain",   "Turret",      "Unit",
                                     "Upgrade", "User",    "Validator",    "Weapon"};

struct PathPart {
    std::string name, index;
};

std::vector<PathPart> path_parts(const std::string& path) {
    std::vector<PathPart> out;
    for (std::size_t at = 0; at <= path.size();) {
        std::size_t end = path.find('.', at);
        if (end == std::string::npos) end = path.size();
        PathPart p{path.substr(at, end - at), std::string()};
        const std::size_t open = p.name.find('[');
        if (open != std::string::npos && p.name.back() == ']') {
            p.index = p.name.substr(open + 1, p.name.size() - open - 2);
            p.name.resize(open);
        }
        out.push_back(std::move(p));
        at = end + 1;
    }
    return out;
}

std::vector<std::vector<const core::XmlNode*>> slots(const std::vector<const core::XmlNode*>& nodes, const std::string& name,
                                                     std::vector<std::string>& keys) {
    std::vector<std::vector<const core::XmlNode*>> out;
    std::size_t next = 0;
    for (const core::XmlNode* n : nodes) {
        if (n->name != name) continue;
        const std::string* at = n->attr("index");
        const std::string key = at ? *at : std::to_string(next++);
        const auto it = std::find(keys.begin(), keys.end(), key);
        if (it == keys.end()) {
            keys.push_back(key);
            out.push_back({n});
        } else {
            out[std::size_t(it - keys.begin())].push_back(n);
        }
    }
    return out;
}

struct Found {
    std::string value;
    std::size_t count = 0;
};

Found look_up(const core::XmlNodeList& top, const std::string& path) {
    Found out;
    std::vector<const core::XmlNode*> at;
    for (const core::XmlNode& n : top) at.push_back(&n);
    const std::vector<PathPart> parts = path_parts(path);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const PathPart& p = parts[i];
        const bool last = i + 1 == parts.size();
        std::vector<const core::XmlNode*> children;
        for (const core::XmlNode* n : at)
            for (const core::XmlNode& c : n->children) children.push_back(&c);
        const std::vector<const core::XmlNode*>& here = i == 0 ? at : children;
        std::vector<std::string> keys;
        const auto found = slots(here, p.name, keys);
        std::vector<const core::XmlNode*> picked;
        if (!p.index.empty()) {
            const auto it = std::find(keys.begin(), keys.end(), p.index);
            if (it != keys.end()) picked = found[std::size_t(it - keys.begin())];
        } else if (!found.empty()) {
            picked = found.front();
        }
        if (last) {
            out.count = found.size();
            for (const core::XmlNode* n : picked)
                if (const std::string* v = n->attr("value")) out.value = *v;
            if (found.empty() && i > 0)
                for (const core::XmlNode* n : at)
                    if (const std::string* v = n->attr(p.name)) {
                        out.value = *v;
                        out.count = 1;
                    }
            return out;
        }
        if (picked.empty()) return out;
        at = std::move(picked);
    }
    return out;
}

std::string clock_text(double seconds) {
    const std::int64_t s = std::max<std::int64_t>(0, script::whole_number(std::ceil(seconds)));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%lld:%02lld", static_cast<long long>(s / 60), static_cast<long long>(s % 60));
    return buf;
}

}

std::string catalog_value_key(const std::string& family, const std::string& entry, const std::string& path, std::int64_t player) {
    return family + "|" + entry + "|" + path + "|" + std::to_string(player);
}

std::string MissionScript::catalog_family(std::int64_t catalog) const {
    for (const char* name : kCatalogs) {
        const Value* v = rt_.vm().global(std::string("c_gameCatalog") + name);
        if (v && v->i == catalog) return std::string("C") + name;
    }
    return {};
}

std::vector<std::string> MissionScript::unit_ability_ids(std::int64_t handle) {
    std::vector<std::string> out;
    const sim::Unit* u = unit(handle);
    if (!u || !cat_) return out;
    for (const std::string& a : cat_->array_links("CUnit", u->catalog_id, "AbilArray"))
        if (!a.empty()) out.push_back(a);
    return out;
}

void MissionScript::leave_waves(std::int64_t handle) {
    in_wave_.erase(handle);
    for (PendingWave& p : pending_waves_) p.w.units.erase(std::remove(p.w.units.begin(), p.w.units.end(), handle), p.w.units.end());
}

bool timer_window_seconds(const script::Vm& vm, const ScriptTimerWindow& w, double& seconds) {
    if (!vm.as<script::TimerObj>(w.timer)) return false;
    seconds = const_cast<script::Vm&>(vm).call_native(w.elapsed ? "TimerGetElapsed" : "TimerGetRemaining", {Value::of_handle(w.timer)}).fixed();
    return true;
}

std::string timer_window_clock(double seconds) {
    const std::int64_t s = std::max<std::int64_t>(0, script::whole_number(std::ceil(seconds)));
    const long long h = s / 3600, m = s / 60 % 60, sec = s % 60;
    char buf[64];
    if (h > 0) std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", h, m, sec);
    else std::snprintf(buf, sizeof buf, "%02lld:%02lld", m, sec);
    return buf;
}

std::vector<std::string> MissionScript::board_lines(int script_player) const {
    std::vector<std::string> out;
    const script::Vm& vm = rt_.vm();
    for (const auto& [id, w] : data_.timer_windows) {
        double seconds = 0.0;
        if (w.shown && timer_window_seconds(vm, w, seconds)) out.push_back(w.title + " " + clock_text(seconds));
    }
    for (const auto& [id, b] : data_.boards) {
        if (!(b.players & player_bit(script_player))) continue;
        if (!b.name.empty()) out.push_back(b.name);
        std::int32_t row = -1;
        std::string line;
        std::map<std::pair<std::int32_t, std::int32_t>, const std::string*> by_row;
        for (const auto& [cell, t] : b.text) by_row[{cell.second, cell.first}] = &t;
        for (const auto& [cell, t] : by_row) {
            if (cell.first != row && !line.empty()) {
                out.push_back(line);
                line.clear();
            }
            row = cell.first;
            if (!line.empty()) line += "  ";
            line += *t;
        }
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

void MissionScript::write_catalog(const char* native, const std::string& family, const std::string& entry, const std::string& path,
                                  std::int64_t player, const std::string& value) {
    data_.catalog_values[catalog_value_key(family, entry, path, player)] = value;
    if (family == "CUnit" && path == kThinkField && !UnitThinking::off()) return;
    const std::string catalog = family.substr(1);
    if (!rt_.vm().catalog_writes() || !(app::script_write_acts(*cat_, catalog, entry, path) || app::catalog_view_acts(*cat_, catalog, entry, path))) {
        note_unsupported(std::string(native) + " " + family + " " + path + " does not reach the running game");
        return;
    }
    for (int p = 0; p < kPlayerAny; ++p) {
        if (player != p && player != kPlayerAny) continue;
        if (player == kPlayerAny && data_.catalog_values.count(catalog_value_key(family, entry, path, p))) continue;
        if (const int owner = world_player(p); owner >= 0) app::write_player_field(world_, *cat_, owner, catalog, entry, path, value);
    }
}

void MissionScript::bind_data_natives() {
    const char* old = std::getenv("OMC_MISSION_DATA_NATIVES_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    auto nothing = [](NativeCall&) { return Value{}; };

    auto stored = [this](const std::string& family, const std::string& entry, const std::string& path, std::int64_t player) {
        auto it = data_.catalog_values.find(catalog_value_key(family, entry, path, player));
        if (it == data_.catalog_values.end() && player != kPlayerAny)
            it = data_.catalog_values.find(catalog_value_key(family, entry, path, kPlayerAny));
        return it == data_.catalog_values.end() ? nullptr : &it->second;
    };
    bind("CatalogFieldValueGet", [this, stored](NativeCall& c) {
        const std::string family = catalog_family(c.i(0));
        if (const std::string* v = stored(family, c.s(1), c.s(2), c.i(3))) return Value::of_string(*v);
        if (!cat_ || family.empty() || !cat_->find(family, c.s(1))) return Value::of_string("");
        return Value::of_string(look_up(cat_->resolved(family, c.s(1)), c.s(2)).value);
    });
    bind("CatalogFieldValueCount", [this](NativeCall& c) {
        const std::string family = catalog_family(c.i(0));
        if (!cat_ || family.empty() || !cat_->find(family, c.s(1))) return Value::of_int(0);
        return Value::of_int(std::int64_t(look_up(cat_->resolved(family, c.s(1)), c.s(2)).count));
    });
    bind("CatalogFieldValueSet", [this](NativeCall& c) {
        const std::string family = catalog_family(c.i(0));
        if (!cat_ || family.empty() || !cat_->find(family, c.s(1))) return Value::of_bool(false);
        write_catalog("CatalogFieldValueSet", family, c.s(1), c.s(2), c.i(3), c.s(4));
        return Value::of_bool(true);
    });
    bind("CatalogEntryIsValid", [this](NativeCall& c) {
        const std::string family = catalog_family(c.i(0));
        return Value::of_bool(cat_ && !family.empty() && cat_->find(family, c.s(1)) != nullptr);
    });
    bind("CatalogReferenceSet", [this](NativeCall& c) {
        const std::string& ref = c.s(0);
        const std::size_t a = ref.find(','), b = a == std::string::npos ? a : ref.find(',', a + 1);
        if (b == std::string::npos) return Value::of_bool(false);
        const std::string family = "C" + ref.substr(0, a), entry = ref.substr(a + 1, b - a - 1), path = ref.substr(b + 1);
        if (!cat_ || !cat_->find(family, entry)) return Value::of_bool(false);
        write_catalog("CatalogReferenceSet", family, entry, path, c.i(1), c.s(2));
        return Value::of_bool(true);
    });

    bind("UnitAbilityCount", [this](NativeCall& c) { return Value::of_int(std::int64_t(unit_ability_ids(c.i(0)).size())); });
    bind("UnitAbilityGet", [this](NativeCall& c) {
        const std::vector<std::string> a = unit_ability_ids(c.i(0));
        const std::int64_t k = c.i(1);
        return Value::of_string(k >= 0 && k < std::int64_t(a.size()) ? a[std::size_t(k)] : std::string());
    });
    const auto book_running_clock = [this](std::uint32_t id, const std::string& ability) {
        static const bool kOld = std::getenv("OMC_CLOCK_BY_NAME_OLD") != nullptr;
        const sim::Unit& u = world_.units()[id];
        if (!kOld && ability_booker_ && cat_ && cat_->find("CAbil", ability) && !(u.ability_cd.empty() && u.defer_cd.empty())) ability_booker_(id, ability);
    };
    bind("UnitAbilityGetCooldown", [this, book_running_clock](NativeCall& c) {
        if (!unit(c.i(0))) return Value::of_fixed(0.0);
        book_running_clock(std::uint32_t(c.i(0) - 1), c.s(1));
        return Value::of_fixed(
            sim::ScriptAccess::ability_cooldown(world_, std::uint32_t(c.i(0) - 1), app::behavior_id_hash(c.s(1))).to_double());
    });
    bind("UnitAbilityAddCooldown", [this](NativeCall& c) {
        if (!unit(c.i(0))) return Value{};
        const std::uint32_t id = std::uint32_t(c.i(0) - 1), tag = app::behavior_id_hash(c.s(1));
        if (ability_booker_ && c.f(3) > 0.0 && !native_switch("OMC_SCRIPT_COOLDOWN_OLD")) ability_booker_(id, c.s(1));
        sim::ScriptAccess::set_ability_cooldown(world_, id, tag, sim::ScriptAccess::ability_cooldown(world_, id, tag) + sim::Fixed::from_double(c.f(3)));
        return Value{};
    });
    bind("UnitAbilityReset", [this, book_running_clock](NativeCall& c) {
        const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        if (a && unit(c.i(0))) book_running_clock(std::uint32_t(c.i(0) - 1), a->ability);
        if (a && unit(c.i(0))) sim::ScriptAccess::set_ability_cooldown(world_, std::uint32_t(c.i(0) - 1), app::behavior_id_hash(a->ability), sim::Fixed());
        return Value{};
    });

    bind("UnitQueueItemGet", [this](NativeCall& c) {
        if (!unit(c.i(0))) return Value::of_string("");
        return Value::of_string(sim::ScriptAccess::queued_type(world_, std::uint32_t(c.i(0) - 1), std::int32_t(c.i(1))));
    });
    bind("UnitIsValid", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        return Value::of_bool(u && u->alive);
    });
    bind("UnitTypeTestAttribute", [this](NativeCall& c) {
        if (!cat_) return Value::of_bool(false);
        for (const core::XmlNode& n : cat_->resolved("CUnit", c.s(0))) {
            if (n.name != "Attributes" || n.attr_or("value", "") != "1") continue;
            const Value* g = rt_.vm().global("c_unitAttribute" + n.attr_or("index", ""));
            if (g && g->i == c.i(1)) return Value::of_bool(true);
        }
        return Value::of_bool(false);
    });
    bind("Log2", [](NativeCall& c) { return Value::of_fixed(c.f(0) > 0 ? std::log2(c.f(0)) : 0.0); });
    bind("FormatNumber", [](NativeCall& c) {
        std::string s = std::to_string(c.i(0));
        for (int at = int(s.size()) - 3; at > (s[0] == '-' ? 1 : 0); at -= 3) s.insert(std::size_t(at), ",");
        return Value::of_string(s);
    });
    bind("PlayerGetColorIndex", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p < 0 || p >= 16) return Value::of_int(0);
        const int set = natives_.player_color[std::size_t(p)];
        if (!c.b(1) && set >= 0) return Value::of_int(set);
        const int map = map_color_[std::size_t(p)];
        return Value::of_int(map >= 0 ? map : p);
    });
    bind("RegionPlayableMap", [this](NativeCall&) {
        auto r = std::make_unique<RegionObj>();
        if (playable_[2] > playable_[0] && playable_[3] > playable_[1]) {
            formats::RegionShape s;
            s.kind = formats::RegionShape::Kind::Rect;
            s.x0 = float(playable_[0]);
            s.y0 = float(playable_[1]);
            s.x1 = float(playable_[2]);
            s.y1 = float(playable_[3]);
            r->region.shapes.push_back(s);
        } else {
            r->entire_map = true;
        }
        return Value::of_handle(rt_.vm().add_object(std::move(r)));
    });

    bind("AIRemoveUnitFromAnyWaves", [this](NativeCall& c) {
        leave_waves(c.i(0));
        return Value{};
    });
    bind("AIRemoveUnitFromAnyWavesAndSetHome", [this](NativeCall& c) {
        leave_waves(c.i(0));
        return Value{};
    });
    bind("CampaignInitAI", nothing);

    bind_board_natives();
}

void MissionScript::bind_board_natives() {
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    auto board = [this](const NativeCall& c) -> ScriptBoard* {
        const auto it = data_.boards.find(std::int32_t(c.i(0)));
        return it == data_.boards.end() ? nullptr : &it->second;
    };
    auto cells = [board](const NativeCall& c, const auto& change) {
        ScriptBoard* b = board(c);
        if (!b) return Value{};
        const std::int32_t col = std::int32_t(c.i(1)), row = std::int32_t(c.i(2));
        const bool every_col = col == kBoardEvery, every_row = row == kBoardEvery;
        const std::int32_t c1 = every_col ? std::min(b->cols, kBoardMostCells) : col, r1 = every_row ? std::min(b->rows, kBoardMostCells) : row;
        for (std::int32_t x = every_col ? 1 : col; x <= c1; ++x)
            for (std::int32_t y = every_row ? 1 : row; y <= r1; ++y) change(*b, std::make_pair(x, y));
        return Value{};
    };
    auto bind_look = [&](const char* name, bool room, void (*set)(ScriptBoardLook&, const NativeCall&)) {
        const script::NativeFn fn = [cells, set](NativeCall& c) {
            return cells(c, [&](ScriptBoard& b, const std::pair<std::int32_t, std::int32_t>& at) { set(b.looks[at], c); });
        };
        if (room) bind_room(name, fn);
        else bind(name, fn);
    };
    bind("BoardCreate", [this](NativeCall& c) {
        const std::int32_t id = data_.next_board++;
        ScriptBoard& b = data_.boards[id];
        b.cols = std::int32_t(c.i(0));
        b.rows = std::int32_t(c.i(1));
        b.name = c.s(2);
        if (c.argc > 3) b.name_color = c.i(3);
        data_.last_board = id;
        return Value::of_int(id);
    });
    bind("BoardLastCreated", [this](NativeCall&) { return Value::of_int(data_.last_board); });
    bind("BoardDestroy", [this](NativeCall& c) {
        data_.boards.erase(std::int32_t(c.i(0)));
        return Value{};
    });
    bind("BoardItemSetText", [cells](NativeCall& c) {
        return cells(c, [&](ScriptBoard& b, const std::pair<std::int32_t, std::int32_t>& at) { b.text[at] = c.s(3); });
    });
    bind("BoardSetState", [this, board](NativeCall& c) {
        ScriptBoard* b = board(c);
        if (!b) return Value{};
        const Value* showing = rt_.vm().global("c_boardStateShowing");
        const PlayerMask players = players_of(c.i(1));
        const std::int64_t state = c.i(2);
        PlayerMask* mask = nullptr;
        if (state == (showing ? showing->i : 0)) mask = &b->players;
        else if (state >= std::int64_t(BoardPart::Title) && state <= std::int64_t(BoardPart::Sorted)) mask = &b->part(BoardPart(state));
        if (mask) *mask = c.b(3) ? (*mask | players) : (*mask & ~players);
        return Value{};
    });
    bind_room("BoardMinimizeShow", [this, board](NativeCall& c) {
        ScriptBoard* b = board(c);
        if (!b) return Value{};
        PlayerMask& mask = b->part(BoardPart::MinimizeButton);
        const PlayerMask players = players_of(c.i(1));
        mask = c.b(2) ? (mask | players) : (mask & ~players);
        return Value{};
    });
    bind("BoardShowAll", [this](NativeCall& c) {
        const PlayerMask players = players_of(c.i(1));
        for (auto& [id, b] : data_.boards) b.players = c.b(0) ? (b.players | players) : (b.players & ~players);
        return Value{};
    });
    bind("BoardSetColumnWidth", [board](NativeCall& c) {
        ScriptBoard* b = board(c);
        if (!b) return Value{};
        const std::int32_t col = std::int32_t(c.i(1)), width = std::int32_t(c.i(2));
        if (col != kBoardEvery) b->column_widths[col] = width;
        else
            for (std::int32_t x = 1; x <= std::min(b->cols, kBoardMostCells); ++x) b->column_widths[x] = width;
        return Value{};
    });
    bind_room("BoardSetGroupCount", [board](NativeCall& c) {
        if (ScriptBoard* b = board(c)) b->groups = std::int32_t(c.i(1));
        return Value{};
    });
    bind_room("BoardRowSetGroup", [board](NativeCall& c) {
        ScriptBoard* b = board(c);
        if (!b) return Value{};
        const std::int32_t row = std::int32_t(c.i(1)), group = std::int32_t(c.i(2));
        if (row != kBoardEvery) b->row_groups[row] = group;
        else
            for (std::int32_t y = 1; y <= std::min(b->rows, kBoardMostCells); ++y) b->row_groups[y] = group;
        return Value{};
    });
    bind_look("BoardItemSetTextColor", false, [](ScriptBoardLook& l, const NativeCall& c) { l.text_color = c.i(3); });
    bind_look("BoardItemSetFontSize", false, [](ScriptBoardLook& l, const NativeCall& c) { l.font_size = std::int32_t(c.i(3)); });
    bind_look("BoardItemSetAlignment", false, [](ScriptBoardLook& l, const NativeCall& c) { l.align = std::int32_t(c.i(3)); });
    bind_look("BoardItemSetIcon", true, [](ScriptBoardLook& l, const NativeCall& c) { (c.b(4) ? l.icon_right : l.icon_left) = c.s(3); });
    bind_look("BoardItemSetProgressShow", false, [](ScriptBoardLook& l, const NativeCall& c) { l.bar = c.b(3); });
    bind_look("BoardItemSetProgressRange", false, [](ScriptBoardLook& l, const NativeCall& c) {
        l.bar_min = c.i(3);
        l.bar_max = c.i(4);
    });
    bind_look("BoardItemSetProgressValue", false, [](ScriptBoardLook& l, const NativeCall& c) { l.bar_value = c.i(3); });
    bind_look("BoardItemSetProgressColor", false, [](ScriptBoardLook& l, const NativeCall& c) { l.bar_colors[std::int32_t(c.i(4))] = c.i(3); });

    bind_timer_window_natives();
}

void MissionScript::bind_timer_window_natives() {
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    bind("TimerWindowCreate", [this](NativeCall& c) {
        const std::int32_t id = data_.next_window++;
        ScriptTimerWindow& w = data_.timer_windows[id];
        w.timer = c.i(0);
        w.title = c.s(1);
        w.shown = c.b(2);
        w.elapsed = c.b(3);
        w.players = w.shown ? kEveryPlayer : 0;
        data_.last_window = id;
        return Value::of_int(id);
    });
    bind("TimerWindowLastCreated", [this](NativeCall&) { return Value::of_int(data_.last_window); });
    auto window = [this](NativeCall& c) -> ScriptTimerWindow* {
        const auto it = data_.timer_windows.find(std::int32_t(c.i(0)));
        return it == data_.timer_windows.end() ? nullptr : &it->second;
    };
    bind_room("TimerWindowDestroy", [this](NativeCall& c) {
        data_.timer_windows.erase(std::int32_t(c.i(0)));
        return Value{};
    });
    bind_room("TimerWindowShow", [this, window](NativeCall& c) {
        ScriptTimerWindow* w = window(c);
        if (!w) return Value{};
        const PlayerMask players = players_of(c.i(1));
        w->players = c.b(2) ? (w->players | players) : (w->players & ~players);
        if (players & ~PlayerMask(1)) w->shown = c.b(2);
        return Value{};
    });
    bind_room("TimerWindowVisible", [window](NativeCall& c) {
        const ScriptTimerWindow* w = window(c);
        return Value::of_bool(w && (native_switch("OMC_MISSION_BOARDS_OLD") ? w->shown : (w->players & player_bit(int(c.i(1)))) != 0));
    });
    bind_room("TimerWindowSetTitle", [window](NativeCall& c) {
        if (ScriptTimerWindow* w = window(c)) w->title = c.s(1);
        return Value{};
    });
    bind_room("TimerWindowSetTimer", [window](NativeCall& c) {
        if (ScriptTimerWindow* w = window(c)) w->timer = c.i(1);
        return Value{};
    });
    bind_room("TimerWindowSetStyle", [window](NativeCall& c) {
        if (ScriptTimerWindow* w = window(c)) {
            w->style = std::int32_t(c.i(1));
            w->elapsed = c.b(2);
        }
        return Value{};
    });
    bind("TimerWindowSetFormat", [window](NativeCall& c) {
        if (ScriptTimerWindow* w = window(c)) w->format = c.s(1);
        return Value{};
    });
    bind("TimerWindowSetColor", [window](NativeCall& c) {
        if (ScriptTimerWindow* w = window(c)) w->colors[std::int32_t(c.i(1))] = {c.i(2), c.i(3)};
        return Value{};
    });
}

}

#include "omc/campaign/menu_items.hpp"

#include "omc/script/state.hpp"

namespace omc::campaign {

static constexpr std::int32_t kCommandRows = 1000, kFlyerRows = 2000, kColourRow = 3000, kRefusalRow = 4000;

void MenuItems::show(std::int32_t item, bool on) {
    if (item != kAny) {
        if (item >= 0 && item <= kLast) asked[item] = on;
        return;
    }
    for (std::int32_t each = 0; each <= kLast; ++each) asked[each] = on;
}

void MenuItems::allow(std::int64_t kind, bool on) {
    if (kind < 0 || kind >= std::int64_t(CommandKind::Count)) return;
    const std::uint32_t bit = 1u << kind;
    commands_off = on ? commands_off & ~bit : commands_off | bit;
}

bool MenuItems::served(std::int64_t kind) {
    for (const CommandKind k : {CommandKind::Buttons, CommandKind::Hotkeys, CommandKind::SmartClick, CommandKind::Minimap, CommandKind::Pings})
        if (kind == std::int64_t(k)) return true;
    return false;
}

void MenuItems::save(script::StateWriter& w) const {
    std::map<std::int32_t, bool> rows = asked;
    for (std::int32_t kind = 0; kind < std::int32_t(CommandKind::Count); ++kind)
        if (off(CommandKind(kind)) && kind != std::int32_t(CommandKind::Buttons) && kind != std::int32_t(CommandKind::Pings)) rows[kCommandRows + kind] = false;
    if (flyer_show >= 0) rows[kFlyerRows + flyer_show] = true;
    if (own_colours) rows[kColourRow] = true;
    if (!refusal.empty()) rows[kRefusalRow] = true;
    w.count(rows.size());
    for (const auto& [item, on] : rows) {
        w.i32(item);
        w.flag(on);
    }
    w.flag(off(CommandKind::Buttons));
    w.flag(off(CommandKind::Pings));
    if (!refusal.empty()) w.text(refusal);
}

void MenuItems::restore(script::StateReader& r) {
    asked.clear();
    commands_off = 0;
    flyer_show = -1;
    own_colours = false;
    refusal.clear();
    bool worded = false;
    for (std::size_t n = r.count(1), k = 0; k < n && r.ok(); ++k) {
        const std::int32_t item = r.i32();
        const bool on = r.flag();
        if (item == kRefusalRow) worded = on;
        else if (item == kColourRow) own_colours = on;
        else if (item >= kFlyerRows) flyer_show = item - kFlyerRows;
        else if (item >= kCommandRows) allow(item - kCommandRows, on);
        else asked[item] = on;
    }
    allow(std::int64_t(CommandKind::Buttons), !r.flag());
    allow(std::int64_t(CommandKind::Pings), !r.flag());
    if (worded) refusal = r.text();
}

}

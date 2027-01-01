#include "omc/campaign/story_panels.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <tuple>
#include <utility>

#include "omc/script/state.hpp"

namespace omc::campaign {

namespace {

constexpr std::size_t kCategorySlot = std::size_t(StoryPanel::Count);
constexpr std::int32_t kNewCategory = 3, kNewEntry = 4;

bool new_state_old() {
    const char* e = std::getenv("OMC_STORY_NEW_OLD");
    return e && *e && *e != '0';
}

bool research_old() {
    const char* e = std::getenv("OMC_RESEARCH_RULES_OLD");
    return e && *e && *e != '0';
}

bool troops_old() {
    const char* e = std::getenv("OMC_TROOP_STATES_OLD");
    return e && *e && *e != '0';
}

bool player_ok(int player) { return player >= 0 && player < kStoryPlayers; }

StoryKind parent_kind(StoryKind kind) {
    if (kind == StoryKind::Item) return StoryKind::Category;
    if (kind == StoryKind::Level) return StoryKind::Track;
    if (kind == StoryKind::Option) return StoryKind::Level;
    return StoryKind::Count;
}

bool buyable(StoryKind kind) { return kind == StoryKind::Item || kind == StoryKind::Option || kind == StoryKind::Troop; }

bool selectable(StoryKind kind) { return kind != StoryKind::Track && kind != StoryKind::Level; }

bool earlier(const StoryInput& a, const StoryInput& b) {
    return a.tick != b.tick ? a.tick < b.tick : a.player < b.player;
}

void put_input(script::StateWriter& w, const StoryInput& in) {
    w.i32(in.tick);
    w.u8(std::uint8_t(in.player));
    w.u8(std::uint8_t(in.action));
    w.u8(std::uint8_t(in.panel));
    w.i32(in.entry);
    w.i32(in.value);
}

template <class E>
E get_enum(script::StateReader& r) {
    const std::uint8_t v = r.u8();
    if (v >= std::uint8_t(E::Count)) {
        r.reject();
        return E{};
    }
    return E(v);
}

StoryInput get_input(script::StateReader& r) {
    StoryInput in;
    in.tick = r.i32();
    in.player = r.u8();
    if (!player_ok(in.player)) r.reject();
    in.action = get_enum<StoryAction>(r);
    in.panel = get_enum<StoryPanel>(r);
    in.entry = r.i32();
    in.value = r.i32();
    return in;
}

}

StoryPanel story_panel_of(StoryKind kind) {
    switch (kind) {
        case StoryKind::Category:
        case StoryKind::Item: return StoryPanel::Store;
        case StoryKind::Track:
        case StoryKind::Level:
        case StoryKind::Option: return StoryPanel::Research;
        case StoryKind::Troop: return StoryPanel::Troops;
        case StoryKind::Report: return StoryPanel::Report;
        default: return StoryPanel::Missions;
    }
}

std::int32_t StoryPanels::create(StoryKind kind, std::int32_t parent) {
    if (kind >= StoryKind::Count) return 0;
    const StoryKind above = parent_kind(kind);
    if (above == StoryKind::Count) {
        if (parent != 0) return 0;
    } else {
        const StoryEntry* p = find(parent);
        if (!p || p->kind != above) return 0;
        if (kind == StoryKind::Option && entries(kind, parent).size() >= kStoryOptionsPerLevel) return 0;
    }
    StoryEntry e;
    e.id = next_id_++;
    e.kind = kind;
    e.parent = parent;
    e.numbers[std::size_t(StoryNumber::Unlocked)] = 1;
    last_[std::size_t(kind)] = e.id;
    const std::int32_t id = e.id;
    entries_.emplace(id, std::move(e));
    ++revision_;
    return id;
}

bool StoryPanels::destroy(std::int32_t id) {
    if (!find(id)) return false;
    std::vector<std::int32_t> doomed{id};
    for (std::size_t i = 0; i < doomed.size(); ++i)
        for (const auto& [child, e] : entries_)
            if (e.parent == doomed[i]) doomed.push_back(child);
    for (std::int32_t d : doomed) forget(d);
    return true;
}

void StoryPanels::forget(std::int32_t id) {
    ++revision_;
    entries_.erase(id);
    for (std::uint8_t f = 0; f < std::uint8_t(StoryExtra::Count); ++f) extras_.erase({id, f});
    for (auto& [other, e] : entries_) {
        (void)other;
        for (StoryNumber f : {StoryNumber::Requires, StoryNumber::Rival})
            if (e.number(f) == id) e.numbers[std::size_t(f)] = 0;
    }
    for (auto& row : chosen_)
        for (std::int32_t& c : row)
            if (c == id) c = 0;
    for (std::int32_t& l : last_)
        if (l == id) l = 0;
}

void StoryPanels::clear(StoryPanel panel) {
    std::vector<std::int32_t> doomed;
    for (const auto& [id, e] : entries_)
        if (belongs(e, panel)) doomed.push_back(id);
    for (std::int32_t id : doomed) destroy(id);
}

std::int32_t StoryPanels::last_created(StoryKind kind) const {
    return kind < StoryKind::Count ? last_[std::size_t(kind)] : 0;
}

const StoryEntry* StoryPanels::find(std::int32_t id) const {
    const auto it = entries_.find(id);
    return it == entries_.end() ? nullptr : &it->second;
}

StoryEntry* StoryPanels::edit(std::int32_t id) {
    ++revision_;
    const auto it = entries_.find(id);
    return it == entries_.end() ? nullptr : &it->second;
}

std::vector<std::int32_t> StoryPanels::entries(StoryKind kind, std::int32_t parent) const {
    std::vector<std::tuple<std::int32_t, std::int32_t, std::int32_t>> found;
    for (const auto& [id, e] : entries_)
        if (e.kind == kind && (parent == 0 || e.parent == parent))
            found.emplace_back(extra(id, StoryExtra::Rank), e.number(StoryNumber::Order), id);
    std::sort(found.begin(), found.end());
    std::vector<std::int32_t> out;
    out.reserve(found.size());
    for (const auto& f : found) out.push_back(std::get<2>(f));
    return out;
}

std::vector<std::int32_t> StoryPanels::visible_entries(int player, StoryKind kind, std::int32_t parent) const {
    std::vector<std::int32_t> out = entries(kind, parent);
    out.erase(std::remove_if(out.begin(), out.end(), [&](std::int32_t id) { return !visible(id, player); }), out.end());
    return out;
}

bool StoryPanels::set_text(std::int32_t id, StoryText field, const std::string& text) {
    StoryEntry* e = edit(id);
    if (!e || field >= StoryText::Count) return false;
    e->texts[std::size_t(field)] = text;
    return true;
}

bool StoryPanels::set_number(std::int32_t id, StoryNumber field, std::int32_t value) {
    StoryEntry* e = edit(id);
    if (!e || field >= StoryNumber::Count) return false;
    if (field == StoryNumber::Rival) return set_rivals(id, value);
    if (field == StoryNumber::Requires && value != 0 && (value == id || !find(value))) return false;
    if (field == StoryNumber::Price && value < 0) return false;
    const bool mission = e->kind == StoryKind::Mission || new_state_old();
    if (field == StoryNumber::State && mission && (value < 0 || value > std::int32_t(StoryMissionState::Locked))) return false;
    e->numbers[std::size_t(field)] = value;
    return true;
}

bool StoryPanels::set_extra(std::int32_t id, StoryExtra field, std::int32_t value) {
    if (!edit(id) || field >= StoryExtra::Count) return false;
    extras_[{id, std::uint8_t(field)}] = value;
    return true;
}

std::int32_t StoryPanels::extra(std::int32_t id, StoryExtra field, std::int32_t otherwise) const {
    const auto it = extras_.find({id, std::uint8_t(field)});
    return it == extras_.end() ? otherwise : it->second;
}

bool StoryPanels::fresh(std::int32_t id) const {
    const StoryEntry* e = find(id);
    if (!e || settled(*e)) return false;
    if (e->kind == StoryKind::Category) return e->number(StoryNumber::State) == kNewCategory;
    return (e->kind == StoryKind::Item || e->kind == StoryKind::Troop) && e->number(StoryNumber::State) == kNewEntry;
}

std::int32_t StoryPanels::taken_in(std::int32_t level) const {
    std::int32_t n = 0;
    for (const auto& [id, e] : entries_) {
        (void)id;
        if (e.kind == StoryKind::Option && e.parent == level && settled(e)) ++n;
    }
    return n;
}

bool StoryPanels::full(std::int32_t level) const { return taken_in(level) >= (research_old() ? 1 : extra(level, StoryExtra::MostPurchases, 1)); }

bool StoryPanels::asks(std::int32_t id) const {
    const StoryEntry* e = find(id);
    if (!e) return false;
    if (e->kind != StoryKind::Option) return e->number(StoryNumber::Rival) != 0;
    return research_old() ? entries(StoryKind::Option, e->parent).size() > 1 : !e->text(StoryText::ContactText).empty();
}

bool StoryPanels::still(std::int32_t id) const {
    const StoryEntry* e = find(id);
    if (!e || e->kind != StoryKind::Troop || troops_old()) return false;
    std::string model = e->text(StoryText::Model);
    for (char& c : model) c = char(std::tolower(static_cast<unsigned char>(c)));
    return (model == "none" || model == "invisible") && !e->text(StoryText::Image).empty();
}

std::string StoryPanels::cost_text(std::int32_t id) const {
    const StoryEntry* e = find(id);
    return e && e->kind == StoryKind::Troop && !troops_old() ? e->text(StoryText::Contact) : std::string();
}

bool StoryPanels::set_rivals(std::int32_t a, std::int32_t b) {
    constexpr std::size_t slot = std::size_t(StoryNumber::Rival);
    StoryEntry* ea = edit(a);
    StoryEntry* eb = edit(b);
    if (!ea || a == b || (b != 0 && !eb)) return false;
    if (eb && (!buyable(ea->kind) || ea->kind != eb->kind)) return false;
    for (StoryEntry* e : {ea, eb}) {
        if (!e) continue;
        if (StoryEntry* old = edit(e->numbers[slot])) old->numbers[slot] = 0;
        e->numbers[slot] = 0;
    }
    ea->numbers[slot] = b;
    if (eb) eb->numbers[slot] = a;
    return true;
}

int StoryPanels::add_line(std::int32_t id, StoryList list, const StoryLine& line) {
    StoryEntry* e = edit(id);
    if (!e || list >= StoryList::Count) return -1;
    auto& lines = e->lists[std::size_t(list)];
    lines.push_back(line);
    return int(lines.size()) - 1;
}

bool StoryPanels::set_line(std::int32_t id, StoryList list, int index, const StoryLine& line) {
    StoryEntry* e = edit(id);
    if (!e || list >= StoryList::Count) return false;
    auto& lines = e->lists[std::size_t(list)];
    if (index < 0 || std::size_t(index) >= lines.size()) return false;
    lines[std::size_t(index)] = line;
    return true;
}

bool StoryPanels::clear_lines(std::int32_t id, StoryList list) {
    StoryEntry* e = edit(id);
    if (!e || list >= StoryList::Count) return false;
    e->lists[std::size_t(list)].clear();
    return true;
}

bool StoryPanels::set_visible(std::int32_t id, std::uint32_t players, bool shown) {
    StoryEntry* e = edit(id);
    if (!e) return false;
    e->shown = shown ? (e->shown | players) : (e->shown & ~players);
    return true;
}

bool StoryPanels::visible(std::int32_t id, int player) const {
    if (!player_ok(player)) return false;
    const StoryEntry* e = find(id);
    if (!e) return false;
    for (; e; e = find(e->parent))
        if (!((e->shown >> player) & 1u)) return false;
    return true;
}

void StoryPanels::set_panel_visible(StoryPanel panel, std::uint32_t players, bool shown) {
    if (panel >= StoryPanel::Count) return;
    ++revision_;
    std::uint32_t& o = open_[std::size_t(panel)];
    o = shown ? (o | players) : (o & ~players);
}

void StoryPanels::set_closable(StoryPanel panel, bool on) {
    if (panel >= StoryPanel::Count || on == closable(panel)) return;
    ++revision_;
    const std::pair<std::int32_t, std::uint8_t> key{0, std::uint8_t(StoryExtra::CloseOff)};
    if ((extras_[key] ^= 1 << int(panel)) == 0) extras_.erase(key);
}

bool StoryPanels::closable(StoryPanel panel) const { return !((extra(0, StoryExtra::CloseOff) >> int(panel)) & 1); }

bool StoryPanels::panel_visible(StoryPanel panel, int player) const {
    return panel < StoryPanel::Count && player_ok(player) && ((open_[std::size_t(panel)] >> player) & 1u);
}

void StoryPanels::set_panel_title(StoryPanel panel, const std::string& title) {
    if (panel >= StoryPanel::Count) return;
    ++revision_;
    titles_[std::size_t(panel)] = title;
}

void StoryPanels::set_balance(int player, std::int64_t amount) {
    if (!player_ok(player)) return;
    ++revision_;
    balance_[std::size_t(player)] = amount;
}

void StoryPanels::set_difficulties(std::vector<std::string> names) {
    ++revision_;
    difficulties_ = std::move(names);
}

std::int64_t StoryPanels::balance(int player) const { return player_ok(player) ? balance_[std::size_t(player)] : 0; }

bool StoryPanels::belongs(const StoryEntry& e, StoryPanel panel) const {
    if (panel == StoryPanel::Archive) return e.kind == StoryKind::Report && e.number(StoryNumber::Archived) != 0;
    return story_panel_of(e.kind) == panel;
}

bool StoryPanels::select(int player, StoryPanel panel, std::int32_t id) {
    if (!player_ok(player) || panel >= StoryPanel::Count) return false;
    ++revision_;
    auto& row = chosen_[std::size_t(player)];
    if (id == 0) {
        row[std::size_t(panel)] = 0;
        return true;
    }
    const StoryEntry* e = find(id);
    if (!e || !selectable(e->kind) || !belongs(*e, panel) || !visible(id, player)) return false;
    if (e->kind == StoryKind::Category) {
        if (row[kCategorySlot] != id) row[std::size_t(panel)] = 0;
        row[kCategorySlot] = id;
        return true;
    }
    if (e->kind == StoryKind::Item) row[kCategorySlot] = e->parent;
    row[std::size_t(panel)] = id;
    return true;
}

std::int32_t StoryPanels::selected(int player, StoryPanel panel) const {
    return player_ok(player) && panel < StoryPanel::Count ? chosen_[std::size_t(player)][std::size_t(panel)] : 0;
}

std::int32_t StoryPanels::selected_category(int player) const {
    return player_ok(player) ? chosen_[std::size_t(player)][kCategorySlot] : 0;
}

bool StoryPanels::settled(const StoryEntry& e) const {
    if (e.kind == StoryKind::Mission) return e.number(StoryNumber::State) == std::int32_t(StoryMissionState::Done);
    return e.number(StoryNumber::Bought) != 0;
}

StoryAccess StoryPanels::access(int player, std::int32_t id) const {
    const StoryEntry* e = find(id);
    if (!e || !visible(id, player)) return StoryAccess::Locked;
    if (settled(*e)) return StoryAccess::Taken;
    if (const StoryEntry* rival = find(e->number(StoryNumber::Rival)))
        if (settled(*rival)) return StoryAccess::ShutOut;
    if (e->kind == StoryKind::Option)
        if (full(e->parent)) return StoryAccess::ShutOut;
    if (e->number(StoryNumber::Unlocked) == 0) return StoryAccess::Locked;
    if (e->kind == StoryKind::Item && !new_state_old() && find(e->parent)->number(StoryNumber::Unlocked) == 0) return StoryAccess::Locked;
    if (e->kind == StoryKind::Mission && e->number(StoryNumber::State) == std::int32_t(StoryMissionState::Locked))
        return StoryAccess::Locked;
    if (const StoryEntry* need = find(e->number(StoryNumber::Requires)))
        if (!settled(*need)) return StoryAccess::Locked;
    const StoryEntry* level = e->kind == StoryKind::Option ? find(e->parent) : e->kind == StoryKind::Level ? e : nullptr;
    if (level) {
        const StoryEntry* track = find(level->parent);
        if (!track || level->number(StoryNumber::Unlocked) == 0 || track->number(StoryNumber::Unlocked) == 0 ||
            track->number(StoryNumber::Points) < level->number(StoryNumber::Points))
            return StoryAccess::Locked;
    }
    if (buyable(e->kind) && balance(player) < e->number(StoryNumber::Price)) return StoryAccess::TooExpensive;
    return StoryAccess::Open;
}

bool StoryPanels::launchable(int player, std::int32_t id) const {
    const StoryEntry* e = find(id);
    if (!e || !visible(id, player)) return false;
    if (e->kind == StoryKind::Report) return !e->text(StoryText::Film).empty() || e->number(StoryNumber::Replay) != 0;
    if (e->kind != StoryKind::Mission) return false;
    const StoryAccess a = access(player, id);
    return a == StoryAccess::Open || (a == StoryAccess::Taken && e->number(StoryNumber::Replay) != 0);
}

bool StoryPanels::submit(const StoryInput& input) {
    if (!player_ok(input.player) || input.action >= StoryAction::Count || input.panel >= StoryPanel::Count) return false;
    queue_.insert(std::upper_bound(queue_.begin(), queue_.end(), input, earlier), input);
    log_.push_back(input);
    return true;
}

void StoryPanels::step(std::int32_t tick) {
    std::size_t due = 0;
    while (due < queue_.size() && queue_[due].tick <= tick) ++due;
    const std::vector<StoryInput> now(queue_.begin(), queue_.begin() + std::ptrdiff_t(due));
    queue_.erase(queue_.begin(), queue_.begin() + std::ptrdiff_t(due));
    for (StoryInput in : now) {
        in.tick = tick;
        apply(in);
    }
}

void StoryPanels::apply(const StoryInput& in) {
    if (!panel_visible(in.panel, in.player)) return;
    if (in.action == StoryAction::Close) {
        set_panel_visible(in.panel, 1u << in.player, false);
        emit(in, StoryEventKind::Closed, 0);
        return;
    }
    StoryEntry* e = edit(in.entry);
    if (!e || !belongs(*e, in.panel) || !visible(in.entry, in.player)) return;
    switch (in.action) {
        case StoryAction::Select:
            if (select(in.player, in.panel, in.entry)) emit(in, StoryEventKind::Selected, 0);
            break;
        case StoryAction::Buy:
            if (buyable(e->kind) && access(in.player, in.entry) == StoryAccess::Open) {
                const std::int32_t price = e->number(StoryNumber::Price);
                if (settles_) {
                    balance_[std::size_t(in.player)] -= price;
                    e->numbers[std::size_t(StoryNumber::Bought)] = 1;
                }
                emit(in, StoryEventKind::Bought, price);
            }
            break;
        case StoryAction::Launch:
            if (launchable(in.player, in.entry)) emit(in, StoryEventKind::Launched, in.value);
            break;
        default: break;
    }
}

void StoryPanels::emit(const StoryInput& in, StoryEventKind kind, std::int32_t value) {
    events_.push_back({serial_++, in.tick, in.player, kind, in.panel, kind == StoryEventKind::Closed ? 0 : in.entry, value});
}

bool StoryPanels::next_event(StoryEvent& out) {
    if (events_.empty()) return false;
    out = events_.front();
    events_.pop_front();
    return true;
}

void StoryPanels::save(script::StateWriter& w) const {
    [[maybe_unused]] const auto& [
        entries_, extras_, next_id_, last_, open_, titles_, chosen_, balance_, difficulties_, settles_, queue_, log_, events_, serial_,
        revision_] = *this;
    w.i32(next_id_);
    w.count(entries_.size());
    for (const auto& [id, e] : entries_) {
        w.i32(id);
        w.u8(std::uint8_t(e.kind));
        w.i32(e.parent);
        w.u32(e.shown);
        for (const std::string& t : e.texts) w.text(t);
        for (std::int32_t n : e.numbers) w.i32(n);
        for (const auto& lines : e.lists) {
            w.count(lines.size());
            for (const StoryLine& l : lines) {
                w.text(l.text);
                w.text(l.image);
                w.i32(l.amount);
                w.flag(l.counted);
                w.flag(l.done);
            }
        }
    }
    for (std::int32_t l : last_) w.i32(l);
    for (std::uint32_t o : open_) w.u32(o);
    for (const std::string& t : titles_) w.text(t);
    for (const auto& row : chosen_)
        for (std::int32_t c : row) w.i32(c);
    for (std::int64_t b : balance_) w.i64(b);
    w.count(difficulties_.size());
    for (const std::string& d : difficulties_) w.text(d);
    w.flag(settles_);
    w.count(queue_.size());
    for (const StoryInput& in : queue_) put_input(w, in);
    w.count(events_.size());
    for (const StoryEvent& ev : events_) {
        w.u32(ev.serial);
        w.i32(ev.tick);
        w.u8(std::uint8_t(ev.player));
        w.u8(std::uint8_t(ev.kind));
        w.u8(std::uint8_t(ev.panel));
        w.i32(ev.entry);
        w.i32(ev.value);
    }
    w.u32(serial_);
}

bool StoryPanels::restore(script::StateReader& r) {
    StoryPanels next;
    next.next_id_ = r.i32();
    std::int32_t before = 0;
    for (std::size_t n = r.count(13); n > 0 && r.ok(); --n) {
        StoryEntry e;
        e.id = r.i32();
        if (e.id <= before || e.id >= next.next_id_) r.reject();
        before = e.id;
        e.kind = get_enum<StoryKind>(r);
        e.parent = r.i32();
        e.shown = r.u32();
        for (std::string& t : e.texts) t = r.text();
        for (std::int32_t& v : e.numbers) v = r.i32();
        for (auto& lines : e.lists) {
            for (std::size_t k = r.count(14); k > 0 && r.ok(); --k) {
                StoryLine l;
                l.text = r.text();
                l.image = r.text();
                l.amount = r.i32();
                l.counted = r.flag();
                l.done = r.flag();
                lines.push_back(std::move(l));
            }
        }
        next.entries_.emplace(e.id, std::move(e));
    }
    for (std::int32_t& l : next.last_) l = r.i32();
    for (std::uint32_t& o : next.open_) o = r.u32();
    for (std::string& t : next.titles_) t = r.text();
    for (auto& row : next.chosen_)
        for (std::int32_t& c : row) c = r.i32();
    for (std::int64_t& b : next.balance_) b = r.i64();
    for (std::size_t n = r.count(4); n > 0 && r.ok(); --n) next.difficulties_.push_back(r.text());
    next.settles_ = r.flag();
    for (std::size_t n = r.count(15); n > 0 && r.ok(); --n) next.queue_.push_back(get_input(r));
    for (std::size_t n = r.count(19); n > 0 && r.ok(); --n) {
        StoryEvent ev;
        ev.serial = r.u32();
        ev.tick = r.i32();
        ev.player = r.u8();
        if (!player_ok(ev.player)) r.reject();
        ev.kind = get_enum<StoryEventKind>(r);
        ev.panel = get_enum<StoryPanel>(r);
        ev.entry = r.i32();
        ev.value = r.i32();
        next.events_.push_back(ev);
    }
    next.serial_ = r.u32();
    if (!r.ok() || !next.sound()) {
        r.reject();
        return false;
    }
    next.log_ = std::move(log_);
    next.revision_ = revision_ + 1;
    *this = std::move(next);
    return true;
}

void StoryPanels::save_more(script::StateWriter& w) const {
    w.count(extras_.size());
    for (const auto& [key, value] : extras_) {
        w.i32(key.first);
        w.u8(key.second);
        w.i32(value);
    }
}

bool StoryPanels::restore_more(script::StateReader& r) {
    extras_.clear();
    for (std::size_t n = r.count(9); n > 0 && r.ok(); --n) {
        const std::int32_t id = r.i32();
        const std::uint8_t field = r.u8();
        const std::int32_t value = r.i32();
        const bool whole = id == 0 && field == std::uint8_t(StoryExtra::CloseOff);
        if ((!whole && !find(id)) || field >= std::uint8_t(StoryExtra::Count) || !extras_.emplace(std::make_pair(id, field), value).second) r.reject();
    }
    return r.ok();
}

bool StoryPanels::sound() const {
    if (next_id_ < 1 || !std::is_sorted(queue_.begin(), queue_.end(), earlier)) return false;
    const auto known = [&](std::int32_t id) { return id == 0 || find(id); };
    for (const auto& [id, e] : entries_) {
        const StoryKind above = parent_kind(e.kind);
        const StoryEntry* p = find(e.parent);
        if (above == StoryKind::Count ? e.parent != 0 : (!p || p->kind != above)) return false;
        if (!known(e.number(StoryNumber::Requires))) return false;
        const StoryEntry* rival = find(e.number(StoryNumber::Rival));
        if (e.number(StoryNumber::Rival) != 0 && (!rival || rival->number(StoryNumber::Rival) != id)) return false;
    }
    for (std::size_t k = 0; k < last_.size(); ++k)
        if (last_[k] != 0 && (!find(last_[k]) || std::size_t(find(last_[k])->kind) != k)) return false;
    for (const auto& row : chosen_)
        for (std::int32_t c : row)
            if (!known(c)) return false;
    return true;
}

}

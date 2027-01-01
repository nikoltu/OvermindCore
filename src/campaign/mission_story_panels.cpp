#include <algorithm>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/formats/film_name.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr std::int64_t kAnyPlayer = 16;
constexpr int kGroupHidden = 2;

bool switched(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

bool store_old() { return switched("OMC_STORE_STATES_OLD"); }

struct PanelFrame {
    StoryPanel panel;
    const char* name;
    std::int64_t fallback;
};

constexpr PanelFrame kPanelFrames[] = {
    {StoryPanel::Troops, "c_syncFrameTypeMercenaryPanel", 9},
    {StoryPanel::Research, "c_syncFrameTypeResearchPanel", 10},
    {StoryPanel::Store, "c_syncFrameTypePurchasePanel", 11},
    {StoryPanel::Report, "c_syncFrameTypeBattleReportPanel", 13},
};

bool story_event_matches(const script::EventReg& r, int player, std::int64_t entry) {
    if (r.args.size() > 1 && r.args[1].i != kAnyPlayer && r.args[1].i != player) return false;
    return r.args.size() <= 2 || r.args[2].i <= 0 || r.args[2].i == entry;
}

struct Binder {
    script::Vm& vm;
    void operator()(const std::string& name, script::NativeFn fn) const {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    }
};

std::int32_t id_of(const NativeCall& c, int i) { return std::int32_t(c.i(i)); }

Value made(std::int32_t v) { return Value::of_int(v); }

struct StoryBinder : Binder {
    StoryPanels& story;

    void text_to(const std::string& name, StoryText field) const {
        (*this)(name, [s = &story, field](NativeCall& c) {
            s->set_text(id_of(c, 0), field, c.s(1));
            return Value{};
        });
    }
    void number_to(const std::string& name, StoryNumber field) const {
        (*this)(name, [s = &story, field](NativeCall& c) {
            s->set_number(id_of(c, 0), field, std::int32_t(c.i(1)));
            return Value{};
        });
    }
    void extra_to(const std::string& name, StoryExtra field) const {
        (*this)(name, [s = &story, field](NativeCall& c) {
            s->set_extra(id_of(c, 0), field, std::int32_t(c.i(1)));
            return Value{};
        });
    }
    void last_of(const std::string& name, StoryKind kind) const {
        (*this)(name, [s = &story, kind](NativeCall&) { return made(s->last_created(kind)); });
    }
    void destroy(const std::string& name) const {
        (*this)(name, [s = &story](NativeCall& c) {
            s->destroy(id_of(c, 0));
            return Value{};
        });
    }
    void state_to(const std::string& name, int disabled, int purchased, int hidden) const {
        (*this)(name, [s = &story, disabled, purchased, hidden](NativeCall& c) {
            const std::int32_t id = id_of(c, 0);
            const int state = int(c.i(1));
            s->set_number(id, StoryNumber::State, state);
            s->set_number(id, StoryNumber::Unlocked, state == disabled ? 0 : 1);
            s->set_number(id, StoryNumber::Bought, state == purchased ? 1 : 0);
            s->set_visible(id, 1u, state != hidden);
            return Value{};
        });
    }
    void clear_with(std::initializer_list<const char*> names, StoryPanel panel, StoryKind kind) const {
        for (const char* all : names)
            (*this)(all, [s = &story, panel, kind](NativeCall&) {
                if (store_old()) s->clear(panel);
                else
                    for (std::int32_t id : s->entries(kind)) s->destroy(id);
                return Value{};
            });
    }
    void ignore(const std::string& name) const {
        (*this)(name, [](NativeCall&) { return Value{}; });
    }
};

}

StoryPanel MissionScript::story_panel_shown() const {
    const bool empty = story_.entries(StoryKind::Category).empty() && story_.entries(StoryKind::Track).empty() && story_.entries(StoryKind::Troop).empty() &&
                       story_.entries(StoryKind::Report).empty();
    if (empty && switched("OMC_EMPTY_WINDOW_OLD")) return StoryPanel::Count;
    for (const PanelFrame& f : kPanelFrames)
        if (panel_frame_shown(f.name, f.fallback) && (!empty || ui_frames_named_.count(1000 + panel_frame(f.name, f.fallback)))) return f.panel;
    return StoryPanel::Count;
}

bool MissionScript::window_lost(std::int64_t frame) const {
    if (switched("OMC_EMPTY_WINDOW_OLD") || story_panel_shown() != StoryPanel::Count) return false;
    return std::any_of(std::begin(kPanelFrames), std::end(kPanelFrames), [&](const PanelFrame& f) { return panel_frame(f.name, f.fallback) == frame; });
}

bool MissionScript::story_input(StoryPanel panel, StoryAction action, std::int32_t entry, int value) {
    if (panel >= StoryPanel::Count || story_panel_shown() != panel) return false;
    const bool close_old = switched("OMC_PANEL_CLOSE_OLD");
    if (!close_old && question_open()) return false;
    script::EventContext ev;
    ev.player = 1;
    ev.target = entry;
    ev.property = value;
    const auto raise = [&](const char* event, std::int64_t about) {
        return rt_.fire(event, [&](const script::EventReg& r) { return story_event_matches(r, 1, about); }, ev);
    };
    if (action == StoryAction::Close) {
        if (!close_old && (!story_.closable(panel) || story_closed_at_ == rt_.vm().now())) return false;
        story_closed_at_ = rt_.vm().now();
        const char* event = panel == StoryPanel::Store      ? "PurchaseExit"
                            : panel == StoryPanel::Research ? "ResearchPanelExit"
                            : panel == StoryPanel::Troops   ? "MercenaryPanelExit"
                                                            : "BattleReportPanelExit";
        if (raise(event, 0) == 0)
            for (const PanelFrame& f : kPanelFrames) {
                const script::Value* frame = f.panel == panel ? rt_.vm().global(f.name) : nullptr;
                if (f.panel == panel) set_ui_frame_visible(1, frame && frame->i >= 0 ? frame->i : f.fallback, false);
            }
        return true;
    }
    const StoryEntry* e = story_.find(entry);
    if (!e || story_panel_of(e->kind) != panel) return false;
    story_.set_balance(0, conversation_value("Credits"));
    const std::int32_t item_before = story_.selected(0, StoryPanel::Store);
    const int category_before = store_category_of(story_.selected_category(0));
    switch (action) {
        case StoryAction::Select:
            if (!story_.select(0, panel, entry)) return false;
            if (panel == StoryPanel::Store && switched("OMC_STORE_EVENTS_OLD")) {
                if (e->kind == StoryKind::Item) raise("PurchaseCategorySelectionChanged", entry);
            } else if (panel == StoryPanel::Store) {
                const int category = store_category_of(story_.selected_category(0));
                if (category != category_before) {
                    ev.target = category;
                    raise("SelectedPurchaseCategoryChanged", category);
                    ev.target = entry;
                }
                if (e->kind == StoryKind::Item && entry != item_before) raise("SelectedPurchaseItemChanged", entry);
            }
            if (panel == StoryPanel::Research) raise("ResearchPanelSelectionChanged", entry);
            if (panel == StoryPanel::Troops) raise("MercenaryPanelSelectionChanged", entry);
            if (panel == StoryPanel::Report) raise("BattleReportPanelSelectionChanged", entry);
            return true;
        case StoryAction::Buy:
            if (story_.access(0, entry) != StoryAccess::Open) return false;
            if (!store_old() && story_.selected(0, panel) != entry && !story_input(panel, StoryAction::Select, entry, 0)) return false;
            if (!story_.select(0, panel, entry)) return false;
            if (panel == StoryPanel::Store) raise("PurchaseMade", entry);
            else if (panel == StoryPanel::Research) raise("ResearchPanelPurchase", entry);
            else if (panel == StoryPanel::Troops) raise("MercenaryPanelPurchase", entry);
            else return false;
            ++purchases_;
            return true;
        case StoryAction::Launch:
            if (panel != StoryPanel::Report || !story_.launchable(0, entry)) return false;
            if (!switched("OMC_REPORT_PICK_OLD")) story_.select(0, panel, entry);
            if (story_.extra(entry, StoryExtra::Scene) && story_.select(0, panel, entry)) raise("BattleReportPanelPlayScene", 0);
            else raise("BattleReportPanelPlayMission", 0);
            return true;
        default: return false;
    }
}

void MissionScript::bind_story_panels() {
    const char* old = std::getenv("OMC_STORY_STORE_OLD");
    if (old && *old && *old != '0') return;
    bind_store_panel();
    bind_research_panel();
    bind_troop_panel();
    bind_report_panel();
    bind_victory_events();
}

bool MissionScript::victory_panel_heard(bool again) const {
    if (switched("OMC_VICTORY_EVENTS_OLD")) return false;
    const char* event = again ? "VictoryPanelPlayMissionAgain" : "VictoryPanelExit";
    for (const script::EventReg& r : rt_.registrations())
        if (!r.done && r.event == event && story_event_matches(r, 1, 0)) return true;
    return false;
}

bool MissionScript::leave_victory_panel(bool again, int difficulty) {
    if (!victory_panel_heard(again)) return false;
    script::EventContext ev;
    ev.player = 1;
    ev.property = difficulty;
    const char* event = again ? "VictoryPanelPlayMissionAgain" : "VictoryPanelExit";
    const std::string named = switched("OMC_ENDING_NAMED_MAP_OLD") ? std::string() : transition_.next_map;
    ending_.left = !again && !ending_.called && !switched("OMC_CAMPAIGN_ENDING_OLD");
    if (rt_.fire(event, [](const script::EventReg& r) { return story_event_matches(r, 1, 0); }, ev) == 0) {
        ending_.left = false;
        return false;
    }
    if (ending_.left) {
        const StepGuard guard(in_step_);
        rt_.vm().run_ready();
    }
    if (ending_.left && !ending_.called && transition_.next_map == named && panel_handler_running(event)) {
        game_over_player_ = game_over_type_ = -1;
        victory_panel_.shown = false;
        return true;
    }
    ending_.left = true;
    close_ending();
    return true;
}

bool MissionScript::panel_handler_running(const char* event) const {
    return std::any_of(rt_.registrations().begin(), rt_.registrations().end(),
                       [&](const script::EventReg& r) { return r.event == event && rt_.trigger_running(r.trigger); });
}

void MissionScript::close_ending() {
    if (!ending_.left) return;
    ending_.left = false;
    ending_.film.clear();
    ending_.quiet_from = 0;
    step_to(rt_.vm().now() + kLeaveTicks);
}

void MissionScript::step_ending(std::int64_t tick) {
    if (!ending_open() || switched("OMC_ENDING_NEXT_MAP_OLD")) return;
    const bool quiet = !transition_.next_map.empty() && !panel_handler_running("VictoryPanelExit") && !credits_shown() && !ending_film_shown();
    if (!quiet) {
        ending_.quiet_from = 0;
    } else if (ending_.quiet_from == 0) {
        ending_.quiet_from = tick;
    } else if (tick - ending_.quiet_from >= kLeaveTicks) {
        const script::Value* win = rt_.vm().global("c_gameOverVictory");
        game_over_player_ = 1;
        game_over_type_ = int(win ? win->i : 1);
        rt_.log("game_over", "the next map is set and the victory window is done");
    }
}

bool MissionScript::ending_film_shown() const {
    const std::int64_t now = rt_.vm().now();
    if (ending_.film.empty() || credits_shown() || now >= ending_.film_end) return false;
    const bool playing = std::any_of(transmissions_.rbegin(), transmissions_.rend(), [&](const Transmission& t) { return t.start_tick == ending_.film_start && t.end_tick >= ending_.film_end; });
    return playing || switched("OMC_FILM_CLEAR_OLD");
}

bool MissionScript::skip_ending_film() {
    const std::string film = ending_.film;
    const std::int64_t start = ending_.film_start;
    if (!ending_film_shown() || !skip_cinematic()) return false;
    if (switched("OMC_FILM_HOLD_OLD")) ending_.film.clear();
    else if (ending_.film == film && ending_.film_start == start) ending_.film_end = rt_.vm().now();
    return true;
}

bool MissionScript::ending_film_held() const {
    return ending_open() && (ending_.quiet_from > 0 || rt_.vm().now() <= ending_.film_end) && !ending_.film.empty() && !ending_film_shown() && !credits_shown() && !switched("OMC_FILM_HOLD_OLD");
}

bool MissionScript::credits_shown() const { return ending_.left && panel_frame_shown("c_syncFrameTypeCreditsPanel", 17); }

double MissionScript::film_source_seconds(const NativeCall& c) {
    if ((!ending_.left && switched("OMC_SCENE_FILM_OLD")) || !film_length_) return 0.0;
    const std::string path = speaker_from_args(c, 0, 5).animation;
    if (!formats::film_file(path)) return 0.0;
    ending_.film = path;
    ending_.film_start = ending_.film_end = rt_.vm().now();
    return film_length_(path) * rt_.speed_multiplier();
}

bool MissionScript::raise_credits_finished(int script_player) {
    if (!credits_shown()) return false;
    const StepGuard guard(in_step_);
    script::EventContext ev;
    ev.player = script_player;
    const bool heard = rt_.fire("GameCreditsFinished", [&](const script::EventReg& r) { return story_event_matches(r, script_player, 0); }, ev) != 0;
    rt_.vm().run_ready();
    return heard;
}

void MissionScript::bind_victory_events() {
    const Binder bind{rt_.vm()};
    bind("EventVictoryPanelDifficultySelected", [](NativeCall& c) { return Value::of_int(std::max(0, c.th.ev.property)); });
}

int MissionScript::store_category_of(std::int32_t group) const {
    const auto it = store_group_category_.find(group);
    return it == store_group_category_.end() ? 0 : it->second;
}

void MissionScript::refresh_store_group(std::int32_t group) {
    const StoryEntry* e = story_.find(group);
    const int cat = store_category_of(group);
    if (!e || store_old() || cat < 1 || std::size_t(cat) > store_categories_.size()) return;
    const auto state = store_category_states_.find(cat);
    const bool closed = state != store_category_states_.end() && state->second == kGroupHidden;
    story_.set_visible(group, 1u, !closed && e->number(StoryNumber::State) != kGroupHidden);
    story_.set_text(group, StoryText::Place, store_categories_[std::size_t(cat - 1)].second);
    story_.set_extra(group, StoryExtra::Rank, store_categories_[std::size_t(cat - 1)].first);
}

void MissionScript::refresh_store_category(std::int64_t category) {
    for (const auto& [group, cat] : store_group_category_)
        if (cat == category) refresh_store_group(group);
}

void MissionScript::bind_store_panel() {
    const StoryBinder bind{{rt_.vm()}, story_};
    bind("PurchaseCategoryCreate", [this](NativeCall& c) {
        store_categories_.push_back({int(c.i(1)), {}});
        return made(std::int32_t(store_categories_.size()));
    });
    bind("PurchaseCategoryLastCreated", [this](NativeCall&) { return made(std::int32_t(store_categories_.size())); });
    bind("PurchaseCategorySetNameText", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(store_categories_.size())) store_categories_[std::size_t(id - 1)].second = c.s(1);
        refresh_store_category(id);
        return Value{};
    });
    bind("PurchaseCategorySetState", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (store_old() || id < 1 || id > std::int64_t(store_categories_.size())) return Value{};
        store_category_states_[int(id)] = int(c.i(1));
        refresh_store_category(id);
        return Value{};
    });
    bind("PurchaseCategorySetSlot", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (store_old() || id < 1 || id > std::int64_t(store_categories_.size())) return Value{};
        store_categories_[std::size_t(id - 1)].first = int(c.i(1));
        refresh_store_category(id);
        return Value{};
    });
    bind("PurchaseSetSelectedPurchaseCategory", [this](NativeCall& c) {
        if (store_old() || store_category_of(story_.selected_category(0)) == c.i(1)) return Value{};
        for (std::int32_t group : story_.visible_entries(0, StoryKind::Category))
            if (store_category_of(group) == c.i(1)) {
                story_.select(0, StoryPanel::Store, group);
                break;
            }
        return Value{};
    });
    bind("PurchaseGroupCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Category);
        story_.set_number(id, StoryNumber::Order, std::int32_t(c.i(2)));
        const std::int64_t cat = c.i(1);
        if (cat >= 1 && cat <= std::int64_t(store_categories_.size()))
            story_.set_text(id, StoryText::Place, store_categories_[std::size_t(cat - 1)].second);
        story_.set_number(id, StoryNumber::Requires, 0);
        store_group_category_[id] = int(cat);
        refresh_store_group(id);
        return made(id);
    });
    bind("PurchaseGetSelectedPurchaseCategory", [this](NativeCall&) {
        return made(store_category_of(story_.selected_category(0)));
    });
    bind.last_of("PurchaseGroupLastCreated", StoryKind::Category);
    bind.text_to("PurchaseGroupSetNameText", StoryText::Name);
    bind.text_to("PurchaseGroupSetTooltipText", StoryText::Tip);
    bind.text_to("PurchaseGroupSetIconFilePath", StoryText::Image);
    bind.text_to("PurchaseGroupSetUnitLink", StoryText::Model);
    bind.number_to("PurchaseGroupSetSlot", StoryNumber::Order);
    bind("PurchaseGroupSetState", [this](NativeCall& c) {
        const std::int32_t id = id_of(c, 0);
        const int state = int(c.i(1));
        story_.set_number(id, StoryNumber::State, state);
        story_.set_number(id, StoryNumber::Unlocked, state == 1 ? 0 : 1);
        story_.set_visible(id, 1u, state != kGroupHidden);
        refresh_store_group(id);
        return Value{};
    });
    bind.destroy("PurchaseGroupDestroy");
    bind("PurchaseItemCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Item, std::int32_t(c.i(1)));
        story_.set_number(id, StoryNumber::Order, std::int32_t(c.i(2)));
        return made(id);
    });
    bind.last_of("PurchaseItemLastCreated", StoryKind::Item);
    bind.text_to("PurchaseItemSetNameText", StoryText::Name);
    bind.text_to("PurchaseItemSetTooltipText", StoryText::Tip);
    bind.text_to("PurchaseItemSetDescriptionText", StoryText::Text);
    bind.text_to("PurchaseItemSetIconFilePath", StoryText::Image);
    bind.text_to("PurchaseItemSetMovieFilePath", StoryText::Film);
    bind.number_to("PurchaseItemSetCost", StoryNumber::Price);
    bind.number_to("PurchaseItemSetSlot", StoryNumber::Order);
    bind.state_to("PurchaseItemSetState", 1, 2, 3);
    bind.destroy("PurchaseItemDestroy");
    bind.extra_to("PurchaseItemSetRecentlyPurchased", StoryExtra::Recent);
    bind("PurchaseItemPurchase", [this](NativeCall& c) {
        story_.set_number(id_of(c, 0), StoryNumber::Bought, 1);
        return Value{};
    });
    bind("PurchaseGetSelectedPurchaseItem", [this](NativeCall&) { return made(story_.selected(0, StoryPanel::Store)); });
    bind("PurchaseSetSelectedPurchaseItem", [this](NativeCall& c) {
        story_.select(0, StoryPanel::Store, std::int32_t(c.i(1)));
        return Value{};
    });
    bind("EventPurchaseMade", [](NativeCall& c) { return Value::of_int(c.th.ev.target); });
    bind.clear_with({"PurchaseItemDestroyAll"}, StoryPanel::Store, StoryKind::Item);
    bind.clear_with({"PurchaseGroupDestroyAll"}, StoryPanel::Store, StoryKind::Category);
    bind("PurchaseCategoryDestroyAll", [this](NativeCall&) {
        story_.clear(StoryPanel::Store);
        store_categories_.clear();
        store_group_category_.clear();
        store_category_states_.clear();
        return Value{};
    });
}

void MissionScript::bind_research_panel() {
    const StoryBinder bind{{rt_.vm()}, story_};
    bind("ResearchCategoryCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Track);
        story_.set_number(id, StoryNumber::Order, std::int32_t(c.i(1)));
        return made(id);
    });
    bind.last_of("ResearchCategoryLastCreated", StoryKind::Track);
    bind.text_to("ResearchCategorySetNameText", StoryText::Name);
    bind.number_to("ResearchCategorySetCurrentLevel", StoryNumber::Points);
    bind.extra_to("ResearchCategorySetLastLevel", StoryExtra::LastPoints);
    bind.number_to("ResearchCategorySetSlot", StoryNumber::Order);
    bind.destroy("ResearchCategoryDestroy");
    bind("ResearchTierCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Level, std::int32_t(c.i(1)));
        story_.set_number(id, StoryNumber::Order, std::int32_t(c.i(2)));
        return made(id);
    });
    bind.last_of("ResearchTierLastCreated", StoryKind::Level);
    bind.number_to("ResearchTierSetRequiredLevel", StoryNumber::Points);
    bind.number_to("ResearchTierSetSlot", StoryNumber::Order);
    bind.extra_to("ResearchTierSetMaxPurchasesAllowed", StoryExtra::MostPurchases);
    bind.destroy("ResearchTierDestroy");
    bind("ResearchItemCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Option, std::int32_t(c.i(1)));
        const int s = int(c.i(2));
        story_.set_number(id, StoryNumber::State, s);
        story_.set_number(id, StoryNumber::Unlocked, s == 1 ? 0 : 1);
        story_.set_number(id, StoryNumber::Bought, s == 2 ? 1 : 0);
        return made(id);
    });
    bind.last_of("ResearchItemLastCreated", StoryKind::Option);
    bind.text_to("ResearchItemSetNameText", StoryText::Name);
    bind.text_to("ResearchItemSetDescriptionText", StoryText::Text);
    bind.text_to("ResearchItemSetTooltipText", StoryText::Tip);
    bind.text_to("ResearchItemSetConfirmationText", StoryText::ContactText);
    bind.text_to("ResearchItemSetIconFilePath", StoryText::Image);
    bind.text_to("ResearchItemSetMovieFilePath", StoryText::Film);
    bind.number_to("ResearchItemSetSlot", StoryNumber::Order);
    bind.state_to("ResearchItemSetState", 1, 2, -1);
    bind.destroy("ResearchItemDestroy");
    bind.extra_to("ResearchItemSetRecentlyPurchased", StoryExtra::Recent);
    bind("ResearchItemPurchase", [this](NativeCall& c) {
        story_.set_number(id_of(c, 0), StoryNumber::Bought, 1);
        return Value{};
    });
    bind("ResearchItemGetSelected", [this](NativeCall&) { return made(story_.selected(0, StoryPanel::Research)); });
    bind("ResearchItemSetSelected", [this](NativeCall& c) {
        story_.select(0, StoryPanel::Research, std::int32_t(c.i(1)));
        return Value{};
    });
    bind.clear_with({"ResearchCategoryDestroyAll"}, StoryPanel::Research, StoryKind::Track);
    bind.clear_with({"ResearchTierDestroyAll"}, StoryPanel::Research, StoryKind::Level);
    bind.clear_with({"ResearchItemDestroyAll"}, StoryPanel::Research, StoryKind::Option);
}

void MissionScript::bind_troop_panel() {
    const StoryBinder bind{{rt_.vm()}, story_};
    bind("MercenaryCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Troop);
        const int s = int(c.i(1));
        story_.set_number(id, StoryNumber::State, s);
        story_.set_number(id, StoryNumber::Unlocked, s == 1 ? 0 : 1);
        story_.set_number(id, StoryNumber::Bought, s == 2 ? 1 : 0);
        story_.set_visible(id, 1u, s != 3);
        return made(id);
    });
    bind.last_of("MercenaryLastCreated", StoryKind::Troop);
    bind.text_to("MercenarySetTitleText", StoryText::Name);
    bind.text_to("MercenarySetDescriptionText", StoryText::Text);
    bind.text_to("MercenarySetUnitText", StoryText::Tech);
    bind.text_to("MercenarySetAvailabilityText", StoryText::Place);
    bind.text_to("MercenarySetSpecialText", StoryText::TechText);
    bind.text_to("MercenarySetTooltipText", StoryText::Tip);
    bind.text_to("MercenarySetImageFilePath", StoryText::Image);
    bind.text_to("MercenarySetModelLink", StoryText::Model);
    bind.text_to("MercenarySetScenePath", StoryText::Film);
    bind.number_to("MercenarySetCost", StoryNumber::Price);
    bind.state_to("MercenarySetState", 1, 2, 3);
    bind.destroy("MercenaryDestroy");
    bind.ignore("MercenarySetRecentlyPurchased");
    bind.text_to("MercenarySetCostText", StoryText::Contact);
    bind("MercenaryPanelSetCloseButtonEnabled", [this](NativeCall& c) {
        if (!switched("OMC_PANEL_CLOSE_OLD")) story_.set_closable(StoryPanel::Troops, c.i(1) != 0);
        return Value{};
    });
    bind.ignore("MercenaryPanelSetDismissButtonEnabled");
    bind("MercenaryPurchase", [this](NativeCall& c) {
        story_.set_number(id_of(c, 0), StoryNumber::Bought, 1);
        return Value{};
    });
    bind("MercenaryGetSelected", [this](NativeCall&) { return made(story_.selected(0, StoryPanel::Troops)); });
    bind("MercenarySetSelected", [this](NativeCall& c) {
        story_.select(0, StoryPanel::Troops, std::int32_t(c.i(1)));
        return Value{};
    });
}

void MissionScript::bind_report_panel() {
    const StoryBinder bind{{rt_.vm()}, story_};
    bind("BattleReportCreate", [this](NativeCall& c) {
        const std::int32_t id = story_.create(StoryKind::Report);
        story_.set_text(id, StoryText::Name, c.s(1));
        const int s = int(c.i(3));
        story_.set_number(id, StoryNumber::State, s);
        story_.set_number(id, StoryNumber::Archived, 1);
        story_.set_extra(id, StoryExtra::Scene, switched("OMC_REPORT_WINDOW_OLD") ? 0 : std::int32_t(c.i(2)));
        story_.set_number(id, StoryNumber::Replay, s == 1 ? 1 : 0);
        story_.set_number(id, StoryNumber::Won, s == 1 ? 1 : 0);
        story_.set_visible(id, 1u, s != 2);
        return made(id);
    });
    bind.last_of("BattleReportLastCreated", StoryKind::Report);
    bind("BattleReportSetState", [this](NativeCall& c) {
        const std::int32_t id = id_of(c, 0);
        const int s = int(c.i(1));
        story_.set_number(id, StoryNumber::State, s);
        story_.set_number(id, StoryNumber::Replay, s == 1 ? 1 : 0);
        story_.set_number(id, StoryNumber::Won, s == 1 ? 1 : 0);
        story_.set_visible(id, 1u, s != 2);
        return Value{};
    });
    bind("BattleReportGetState", [this](NativeCall& c) {
        const StoryEntry* e = story_.find(id_of(c, 0));
        return Value::of_int(e ? e->number(StoryNumber::State) : 0);
    });
    bind.number_to("BattleReportSetPriority", StoryNumber::Order);
    bind.text_to("BattleReportSetButtonText", StoryText::Name);
    bind.text_to("BattleReportSetMissionText", StoryText::Text);
    bind.text_to("BattleReportSetMissionImage", StoryText::Image);
    bind.text_to("BattleReportSetResearchTitle", StoryText::Tech);
    bind.text_to("BattleReportSetResearchText", StoryText::TechText);
    bind.text_to("BattleReportSetBonusTitle", StoryText::Contact);
    bind.text_to("BattleReportSetBonusText", StoryText::ContactText);
    if (!switched("OMC_REPORT_WINDOW_OLD")) {
        bind.text_to("BattleReportSetBestTimeText", StoryText::Tip);
        bind.text_to("BattleReportSetButtonImage", StoryText::ContactImage);
        bind.text_to("BattleReportSetSceneText", StoryText::Text);
        bind.text_to("BattleReportSetSceneImage", StoryText::Image);
        bind.extra_to("BattleReportSetShownInMissionTotal", StoryExtra::InTotal);
        const auto level = [this](std::int32_t id, int which, const std::function<void(StoryLine&)>& change) {
            constexpr int kMostLevels = 8;
            const StoryEntry* e = story_.find(id);
            if (!e || which < 1 || which > kMostLevels) return;
            while (int(e->list(StoryList::Statistics).size()) < which) story_.add_line(id, StoryList::Statistics, StoryLine{});
            StoryLine line = e->list(StoryList::Statistics)[std::size_t(which - 1)];
            change(line);
            story_.set_line(id, StoryList::Statistics, which - 1, line);
        };
        bind("BattleReportSetDifficultyLevelCompleted", [level](NativeCall& c) {
            const bool done = c.i(2) != 0;
            level(id_of(c, 0), int(c.i(1)), [done](StoryLine& l) { l.done = done; });
            return Value{};
        });
        bind("BattleReportSetDifficultyLevelBestTimeText", [level](NativeCall& c) {
            const std::string text = c.s(2);
            level(id_of(c, 0), int(c.i(1)), [&text](StoryLine& l) { l.text = text; });
            return Value{};
        });
        bind("BattleReportAddAchievement", [this](NativeCall& c) {
            StoryLine line;
            line.text = c.s(1);
            story_.add_line(id_of(c, 0), StoryList::Rewards, line);
            return Value{};
        });
    }
    bind.ignore("BattleReportSetBestTimeText");
    bind.ignore("BattleReportSetButtonImage");
    bind.ignore("BattleReportSetSceneText");
    bind.ignore("BattleReportSetSceneImage");
    bind.ignore("BattleReportSetShownInMissionTotal");
    bind.ignore("BattleReportSetDifficultyLevelCompleted");
    bind.ignore("BattleReportSetDifficultyLevelBestTimeText");
    bind.ignore("BattleReportAddAchievement");
    bind.destroy("BattleReportDestroy");
    bind("BattleReportPanelSetSelectedBattleReport", [this](NativeCall& c) {
        story_.select(0, StoryPanel::Report, std::int32_t(c.i(1)));
        return Value{};
    });
    bind("BattleReportPanelGetSelectedBattleReport", [this](NativeCall&) { return made(story_.selected(0, StoryPanel::Report)); });
    bind("EventBattleReportPanelMissionSelected", [](NativeCall& c) { return Value::of_int(c.th.ev.target); });
    bind("EventBattleReportPanelDifficultySelected", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });
    bind("EventBattleReportPanelSceneSelected", [](NativeCall& c) { return Value::of_int(c.th.ev.target); });
}

}

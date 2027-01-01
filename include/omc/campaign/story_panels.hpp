#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace omc::script {
class StateReader;
class StateWriter;
}

namespace omc::campaign {

inline constexpr int kStoryPlayers = 32;
inline constexpr std::size_t kStoryOptionsPerLevel = 2;

enum class StoryPanel : std::uint8_t { Missions, Store, Research, Troops, Report, Archive, Count };
enum class StoryKind : std::uint8_t { Mission, Category, Item, Track, Level, Option, Troop, Report, Count };
enum class StoryMissionState : std::int32_t { New, Open, Done, Locked };
enum class StoryAccess : std::uint8_t { Open, TooExpensive, Locked, ShutOut, Taken };

enum class StoryText : std::uint8_t {
    Name, Place, Text, Image, Model, Film, Contact, ContactText, ContactImage, Tech, TechText, TechImage, Tip, Count
};

enum class StoryNumber : std::uint8_t {
    State, Difficulty, Price, Points, Requires, Rival, Bought, Unlocked, Order, Replay, Won, Seconds, Archived, Count
};

enum class StoryList : std::uint8_t { Objectives, Rewards, Statistics, Count };

enum class StoryExtra : std::uint8_t { Rank, MostPurchases, LastPoints, CloseOff, Scene, InTotal, Recent, Count };

struct StoryLine {
    std::string text;
    std::string image;
    std::int32_t amount = 0;
    bool counted = false;
    bool done = false;
};

struct StoryEntry {
    std::int32_t id = 0;
    StoryKind kind = StoryKind::Mission;
    std::int32_t parent = 0;
    std::uint32_t shown = 0xffffffffu;
    std::array<std::string, std::size_t(StoryText::Count)> texts;
    std::array<std::int32_t, std::size_t(StoryNumber::Count)> numbers{};
    std::array<std::vector<StoryLine>, std::size_t(StoryList::Count)> lists;

    const std::string& text(StoryText f) const { return texts[std::size_t(f)]; }
    std::int32_t number(StoryNumber f) const { return numbers[std::size_t(f)]; }
    const std::vector<StoryLine>& list(StoryList f) const { return lists[std::size_t(f)]; }
};

enum class StoryAction : std::uint8_t { Select, Buy, Launch, Close, Count };
enum class StoryEventKind : std::uint8_t { Selected, Bought, Launched, Closed, Count };

struct StoryInput {
    std::int32_t tick = 0;
    std::int32_t player = 0;
    StoryAction action = StoryAction::Select;
    StoryPanel panel = StoryPanel::Missions;
    std::int32_t entry = 0;
    std::int32_t value = 0;
};

struct StoryEvent {
    std::uint32_t serial = 0;
    std::int32_t tick = 0;
    std::int32_t player = 0;
    StoryEventKind kind = StoryEventKind::Selected;
    StoryPanel panel = StoryPanel::Missions;
    std::int32_t entry = 0;
    std::int32_t value = 0;
};

StoryPanel story_panel_of(StoryKind kind);

class StoryPanels {
  public:
    std::int32_t create(StoryKind kind, std::int32_t parent = 0);
    bool destroy(std::int32_t id);
    void clear(StoryPanel panel);
    std::int32_t last_created(StoryKind kind) const;

    const StoryEntry* find(std::int32_t id) const;
    std::vector<std::int32_t> entries(StoryKind kind, std::int32_t parent = 0) const;
    std::vector<std::int32_t> visible_entries(int player, StoryKind kind, std::int32_t parent = 0) const;

    bool set_text(std::int32_t id, StoryText field, const std::string& text);
    bool set_number(std::int32_t id, StoryNumber field, std::int32_t value);
    bool set_extra(std::int32_t id, StoryExtra field, std::int32_t value);
    std::int32_t extra(std::int32_t id, StoryExtra field, std::int32_t otherwise = 0) const;
    bool fresh(std::int32_t id) const;
    bool recent(std::int32_t id) const { return extra(id, StoryExtra::Recent) != 0; }
    std::int32_t taken_in(std::int32_t level) const;
    bool full(std::int32_t level) const;
    bool asks(std::int32_t id) const;
    bool still(std::int32_t id) const;
    std::string cost_text(std::int32_t id) const;
    bool set_rivals(std::int32_t a, std::int32_t b);
    int add_line(std::int32_t id, StoryList list, const StoryLine& line);
    bool set_line(std::int32_t id, StoryList list, int index, const StoryLine& line);
    bool clear_lines(std::int32_t id, StoryList list);
    bool set_visible(std::int32_t id, std::uint32_t players, bool shown);
    bool visible(std::int32_t id, int player) const;

    void set_panel_visible(StoryPanel panel, std::uint32_t players, bool shown);
    bool panel_visible(StoryPanel panel, int player) const;
    void set_closable(StoryPanel panel, bool on);
    bool closable(StoryPanel panel) const;
    void set_panel_title(StoryPanel panel, const std::string& title);
    const std::string& panel_title(StoryPanel panel) const { return titles_[std::size_t(panel)]; }

    void set_balance(int player, std::int64_t amount);
    std::int64_t balance(int player) const;
    void set_difficulties(std::vector<std::string> names);
    const std::vector<std::string>& difficulties() const { return difficulties_; }
    void set_settles(bool on) { settles_ = on; }
    bool settles() const { return settles_; }

    bool select(int player, StoryPanel panel, std::int32_t id);
    std::int32_t selected(int player, StoryPanel panel) const;
    std::int32_t selected_category(int player) const;

    StoryAccess access(int player, std::int32_t id) const;
    bool launchable(int player, std::int32_t id) const;

    bool submit(const StoryInput& input);
    void step(std::int32_t tick);
    bool next_event(StoryEvent& out);
    std::size_t waiting() const { return queue_.size(); }
    const std::vector<StoryInput>& log() const { return log_; }

    std::uint32_t revision() const { return revision_; }

    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
    bool has_more() const { return !extras_.empty(); }
    void save_more(script::StateWriter& w) const;
    bool restore_more(script::StateReader& r);

  private:
    static constexpr std::size_t kPanels = std::size_t(StoryPanel::Count);

    StoryEntry* edit(std::int32_t id);
    bool settled(const StoryEntry& e) const;
    bool belongs(const StoryEntry& e, StoryPanel panel) const;
    void forget(std::int32_t id);
    void apply(const StoryInput& in);
    void emit(const StoryInput& in, StoryEventKind kind, std::int32_t value);
    bool sound() const;

    std::map<std::int32_t, StoryEntry> entries_;
    std::map<std::pair<std::int32_t, std::uint8_t>, std::int32_t> extras_;
    std::int32_t next_id_ = 1;
    std::array<std::int32_t, std::size_t(StoryKind::Count)> last_{};
    std::array<std::uint32_t, kPanels> open_{};
    std::array<std::string, kPanels> titles_;
    std::array<std::array<std::int32_t, kPanels + 1>, kStoryPlayers> chosen_{};
    std::array<std::int64_t, kStoryPlayers> balance_{};
    std::vector<std::string> difficulties_;
    bool settles_ = true;
    std::vector<StoryInput> queue_;
    std::vector<StoryInput> log_;
    std::deque<StoryEvent> events_;
    std::uint32_t serial_ = 0;
    std::uint32_t revision_ = 1;
};

}

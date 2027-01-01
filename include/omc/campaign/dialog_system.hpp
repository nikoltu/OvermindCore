#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/per_player.hpp"
#include "omc/core/fixed.hpp"

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

enum class DialogAnchor : std::uint8_t { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight };
enum class DialogItemType : std::uint8_t { Button, Label, Image, CheckBox, Slider, List, PullDown, Progress, Edit, Film };
enum class DialogImageShape : std::uint8_t { Stretch, NineSlice, EndCap, Border, Across };
enum class DialogEventType : std::uint8_t { Clicked, Checked, SelectionChanged, ValueChanged, TextChanged, MouseEntered, MouseLeft };
inline constexpr int kDialogEventTypes = 7;

DialogItemType dialog_item_type(std::int64_t kind);

struct DialogColor {
    std::uint8_t r = 255, g = 255, b = 255;
    bool set = false;
    bool operator==(const DialogColor& o) const { return r == o.r && g == o.g && b == o.b && set == o.set; }
};

struct DialogImage {
    std::string ref;
    DialogImageShape shape = DialogImageShape::Stretch;
    bool tiled = false;
};

struct DialogPlace {
    DialogAnchor anchor = DialogAnchor::TopLeft;
    std::int32_t x = 0, y = 0;
    std::int32_t beside = 0;
    DialogAnchor beside_anchor = DialogAnchor::TopLeft;
};

struct DialogSize {
    std::int32_t w = 0, h = 0;
};

struct DialogRange {
    sim::Fixed low{}, high = sim::Fixed::from_int(100), step{};
};

struct DialogFilm {
    std::string path;
    bool loop = false;
    bool playing = false;
    std::int64_t start_tick = 0;
    std::int64_t played_ticks = 0;
    std::int64_t position(std::int64_t tick) const { return played_ticks + (playing && tick > start_tick ? tick - start_tick : 0); }
};

struct DialogFade {
    std::int32_t from = 0;
    std::int64_t start_tick = 0;
    std::int64_t end_tick = 0;
};

struct Dialog {
    std::int32_t id = 0;
    PerPlayer<DialogSize> size;
    PerPlayer<DialogPlace> place;
    PerPlayer<bool> visible{false};
    PerPlayer<DialogImage> image;
    PerPlayer<bool> image_visible{true};
    PerPlayer<std::int32_t> transparency{0};
    PerPlayer<DialogColor> color;
    PerPlayer<std::string> title;
    PerPlayer<bool> full_screen{false};
    std::int32_t channel = 0;
    std::int32_t order = 0;
};

struct DialogItem {
    std::int32_t id = 0;
    std::int32_t dialog = 0;
    DialogItemType type = DialogItemType::Label;
    PerPlayer<DialogSize> size;
    PerPlayer<DialogPlace> place;
    PerPlayer<std::string> text, style, tooltip;
    PerPlayer<DialogColor> color;
    PerPlayer<DialogImage> image, hover_image;
    PerPlayer<std::int32_t> transparency{0};
    PerPlayer<bool> enabled{true}, visible{true}, desaturated{false}, mouse{false}, checked{false};
    PerPlayer<std::int32_t> selected{-1};
    PerPlayer<std::vector<std::string>> entries;
    PerPlayer<DialogRange> range;
    PerPlayer<sim::Fixed> value;
    PerPlayer<std::int32_t> text_limit{255};
    PerPlayer<DialogFilm> film;
    PerPlayer<DialogFade> fade;
    std::string look, part;
    std::int32_t part_of = 0;
    bool visible_set = false;
    PerPlayer<bool> full{false};
    std::int32_t transparency_at(int player, std::int64_t tick) const;
};

struct DialogInput {
    DialogEventType type = DialogEventType::Clicked;
    std::int32_t player = 0;
    std::int32_t item = 0;
    std::int32_t value = 0;
    std::string text;
};

struct DialogEvent {
    DialogEventType type = DialogEventType::Clicked;
    std::int32_t player = 0;
    std::int32_t dialog = 0;
    std::int32_t item = 0;
    std::int32_t value = 0;
    std::string text;
};

std::string encode_dialog_input(const DialogInput& in);
bool decode_dialog_input(std::int32_t item, std::int32_t value, const std::string& text, DialogInput& out);

class DialogSystem {
public:
    std::int32_t create_dialog(std::int32_t w, std::int32_t h, DialogAnchor anchor, std::int32_t x, std::int32_t y);
    std::int32_t create_item(std::int32_t dialog, DialogItemType type, const std::string& look = {});
    std::int32_t create_part(std::int32_t item, DialogItemType type, const std::string& part);
    bool destroy_dialog(std::int32_t dialog);
    bool destroy_item(std::int32_t item);
    void destroy_all();
    std::int32_t last_dialog() const { return last_dialog_; }
    std::int32_t last_item() const { return last_item_; }
    const Dialog* dialog(std::int32_t id) const;
    const DialogItem* item(std::int32_t id) const;
    const std::map<std::int32_t, Dialog>& dialogs() const { return dialogs_; }
    const std::map<std::int32_t, DialogItem>& items() const { return items_; }
    std::vector<const Dialog*> draw_order(int player) const;

    bool set_dialog_size(std::int32_t d, PlayerMask p, std::int32_t w, std::int32_t h);
    bool set_dialog_place(std::int32_t d, PlayerMask p, DialogAnchor anchor, std::int32_t x, std::int32_t y);
    bool set_dialog_place_beside(std::int32_t d, PlayerMask p, DialogAnchor anchor, std::int32_t other, DialogAnchor other_anchor,
                                 std::int32_t x, std::int32_t y);
    bool set_dialog_visible(std::int32_t d, PlayerMask p, bool on);
    bool set_dialog_image(std::int32_t d, PlayerMask p, const DialogImage& image);
    bool set_dialog_image_visible(std::int32_t d, PlayerMask p, bool on);
    bool set_dialog_transparency(std::int32_t d, PlayerMask p, std::int32_t percent);
    bool set_dialog_title(std::int32_t d, PlayerMask p, const std::string& title);
    bool set_dialog_full_screen(std::int32_t d, PlayerMask p, bool on);
    bool set_dialog_channel(std::int32_t d, std::int32_t channel);
    bool set_dialog_order(std::int32_t d, std::int32_t order);

    bool set_size(std::int32_t i, PlayerMask p, std::int32_t w, std::int32_t h);
    bool set_full(std::int32_t i, PlayerMask p, bool on);
    bool set_place(std::int32_t i, PlayerMask p, DialogAnchor anchor, std::int32_t x, std::int32_t y);
    bool set_place_beside(std::int32_t i, PlayerMask p, DialogAnchor anchor, std::int32_t other, DialogAnchor other_anchor, std::int32_t x,
                          std::int32_t y);
    bool set_text(std::int32_t i, PlayerMask p, const std::string& text);
    bool set_style(std::int32_t i, PlayerMask p, const std::string& style);
    bool set_tooltip(std::int32_t i, PlayerMask p, const std::string& text);
    bool set_color(std::int32_t i, PlayerMask p, const DialogColor& color);
    bool set_image(std::int32_t i, PlayerMask p, const DialogImage& image);
    bool set_hover_image(std::int32_t i, PlayerMask p, const DialogImage& image);
    bool set_transparency(std::int32_t i, PlayerMask p, std::int32_t percent);
    bool fade_transparency(std::int32_t i, PlayerMask p, std::int32_t percent, std::int64_t tick, std::int64_t ticks);
    bool set_enabled(std::int32_t i, PlayerMask p, bool on);
    bool set_visible(std::int32_t i, PlayerMask p, bool on);
    bool set_desaturated(std::int32_t i, PlayerMask p, bool on);
    bool set_checked(std::int32_t i, PlayerMask p, bool on);
    bool set_range(std::int32_t i, PlayerMask p, sim::Fixed low, sim::Fixed high, sim::Fixed step);
    bool set_value(std::int32_t i, PlayerMask p, sim::Fixed value);
    bool set_text_limit(std::int32_t i, PlayerMask p, std::int32_t bytes);
    bool add_entry(std::int32_t i, PlayerMask p, const std::string& text);
    bool remove_entry(std::int32_t i, PlayerMask p, std::int32_t at);
    bool select(std::int32_t i, PlayerMask p, std::int32_t at);
    bool set_film(std::int32_t i, PlayerMask p, const std::string& path, bool loop);
    bool play_film(std::int32_t i, PlayerMask p, bool on, std::int64_t tick);
    bool rewind_film(std::int32_t i, PlayerMask p, std::int64_t tick);

    bool shown(std::int32_t item, int player) const;
    static sim::Fixed fit_value(const DialogRange& range, sim::Fixed value);

    void submit(const DialogInput& in);
    void begin_tick() { due_ = queue_.size(); }
    bool next_event(DialogEvent& out);
    std::size_t queued() const { return queue_.size(); }

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

private:
    Dialog* find_dialog(std::int32_t id);
    DialogItem* find_item(std::int32_t id);
    DialogItem* find_item(std::int32_t id, DialogItemType a, DialogItemType b);
    bool reaches(std::int32_t from, std::int32_t to, int player) const;
    bool apply(const DialogInput& in, DialogEvent& out);
    bool consistent() const;

    std::map<std::int32_t, Dialog> dialogs_;
    std::map<std::int32_t, DialogItem> items_;
    std::deque<DialogInput> queue_;
    std::size_t due_ = 0;
    std::int32_t next_id_ = 1;
    std::int32_t last_dialog_ = 0, last_item_ = 0;
};

}

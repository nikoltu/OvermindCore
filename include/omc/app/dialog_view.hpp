#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/ui_page.hpp"
#include "omc/campaign/dialog_system.hpp"
#include "omc/platform/screen_size.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

class DialogTemplates;

struct DialogLook {
    campaign::DialogImage dialog, button, button_hover, check_off, check_on, slider_track, slider_thumb, list, pull_down, progress_back,
        progress_fill, edit, tooltip;
    std::string title_style, text_style, tooltip_style, button_style;
};

struct DialogHost {
    std::function<ui::PaintImage(const std::string& ref)> image;
    std::function<const render::OverlayFont*(const std::string& font)> font;
    std::function<ui::PaintImage(std::int32_t item, const campaign::DialogFilm& film, double seconds)> film;
    std::function<void(const campaign::DialogInput&)> send;
    DialogTemplates* templates = nullptr;
    const ui::StyleSet* styles = nullptr;
    std::function<platform::ScreenCover()> cover;
    double seconds_per_tick = 0.0;
};

bool halves_alike(const ui::PaintImage& sheet);

struct DialogPointer {
    float x = -1.0f, y = -1.0f;
    bool down = false;
    int wheel = 0;
    double now_ms = 0.0;
};

class DialogView {
public:
    DialogView(int player, DialogHost host, DialogLook look = {}) : player_(player), host_(std::move(host)), look_(std::move(look)) {}

    void forget();
    void set_growing(std::int32_t dialog) { growing_ = dialog; }
    void update(const campaign::DialogSystem& dialogs, std::uint32_t view_w, std::uint32_t view_h);
    void pointer(const campaign::DialogSystem& dialogs, const DialogPointer& in);
    bool type_text(const campaign::DialogSystem& dialogs, const std::string& text);
    bool key(const campaign::DialogSystem& dialogs, const std::string& name);
    void draw(const campaign::DialogSystem& dialogs, double tick, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h);

    bool covers(float x, float y) const;
    bool typing() const { return focus_ != 0; }
    std::int32_t hovered() const { return hover_; }
    ui::Rect dialog_rect(std::int32_t dialog) const;
    std::vector<ui::Rect> taken(const campaign::DialogSystem& dialogs) const;
    ui::Rect item_rect(std::int32_t item) const;

private:
    struct Popup {
        ui::Rect rect;
        int rows = 0;
    };

    ui::Rect place(const campaign::DialogPlace& p, const campaign::DialogSize& s, const ui::Rect& in, const ui::Rect* by) const;
    void keep_clear(campaign::DialogAnchor anchor, ui::Rect& r) const;
    ui::Rect px(const ui::Rect& r) const;
    UiPageHost page_host() const;
    float text_height(const std::string& text, const std::string& style, float wide) const;
    void grow(const campaign::DialogSystem& dialogs);
    void add_item(UiPage& page, const campaign::DialogItem& i, float alpha, bool bare = false);
    void add_values(UiPage& page, const campaign::DialogSystem& dialogs, const campaign::DialogItem& root, float alpha, std::int64_t tick);
    void add_rows(UiPage& page, const ui::Rect& r, const campaign::DialogItem& i, int first, int rows, float alpha) const;
    void add_tooltip(UiPage& page, const campaign::DialogItem& i) const;
    ui::PaintImage image(const std::string& ref);
    ui::PaintImage half(const std::string& ref, bool lower);
    bool two_states(const std::string& ref);
    void trace(const campaign::DialogSystem& dialogs, std::int64_t tick);
    Popup popup(const campaign::DialogItem& i) const;
    int row_at(const campaign::DialogItem& i, float y, const ui::Rect& r, int rows) const;
    int first_row(const campaign::DialogItem& i, int rows) const;
    sim::Fixed value_at(const campaign::DialogItem& i, float x, float y) const;
    const campaign::DialogItem* near_item(const campaign::DialogSystem& dialogs) const;
    bool drag_rows(const campaign::DialogItem& i, int rows, bool pressed);
    void send(campaign::DialogEventType type, std::int32_t item, std::int32_t value = 0, const std::string& text = {});
    void leave_edit(const campaign::DialogSystem& dialogs, bool keep);

    int player_ = 0;
    DialogHost host_;
    DialogLook look_;
    std::uint32_t view_w_ = 0, view_h_ = 0;
    float scale_ = 1.0f;
    ui::Rect canvas_, safe_;
    std::vector<std::int32_t> dialog_order_;
    std::map<std::int32_t, ui::Rect> dialog_rects_, item_rects_;
    std::map<std::int32_t, bool> dialog_solid_, templated_;
    struct Grown {
        std::int32_t down = 0, taller = 0;
    };
    std::map<std::int32_t, Grown> grown_;
    std::string grown_tag_;
    std::int32_t growing_ = 0, dialog_taller_ = 0;
    std::map<std::int32_t, int> scroll_;
    std::map<std::int32_t, sim::Fixed> drag_;
    std::map<std::string, std::vector<std::uint8_t>> grey_, halves_;
    std::map<std::string, bool> two_states_;
    std::string traced_;
    std::map<std::int32_t, ui::PaintImage> film_images_;
    std::int32_t hover_ = 0, press_ = 0, focus_ = 0, open_ = 0;
    std::string typed_;
    float mouse_x_ = -1.0f, mouse_y_ = -1.0f;
    bool down_ = false, dragged_ = false, tip_held_ = false;
    double press_ms_ = 0.0;
    float drag_y_ = 0.0f;
    int drag_first_ = 0;
};

}

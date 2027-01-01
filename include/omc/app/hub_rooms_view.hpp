#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/console_paint.hpp"
#include "omc/campaign/hub_rooms.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

class RetailGlue;

using HubOutline = std::vector<std::pair<float, float>>;

struct HubUnit {
    std::uint32_t unit = 0;
    std::vector<HubOutline> outlines;
};

struct HubFrame {
    std::vector<HubUnit> units;
    std::function<std::uint32_t(float x, float y)> pick;
    float tick_part = 0.0f;
};

struct HubViewInput {
    float x = -1.0f, y = -1.0f;
    bool down = false;
    bool touch = false;
    float wheel = 0.0f;
    bool up = false, below = false, left = false, right = false;
    bool page_up = false, page_down = false;
    bool tab = false, shift_tab = false, enter = false, escape = false;
    int digit = 0;
    double clock_ms = 0.0;
};

enum class HubLabel : std::uint8_t { Resume, Load, Save, Options, Quit, Menu, Back, Skip, Count };
using HubLabels = std::array<std::string, std::size_t(HubLabel::Count)>;
HubLabels hub_labels();

struct HubHot {
    enum class Kind : std::uint8_t { Object, Room, Menu, Entry, Back };
    Kind kind = Kind::Object;
    std::int32_t id = 0;
    ui::Rect rect;
    ui::Rect clip;
    bool enabled = true;
    std::string tip;
    std::string frame;
};

enum class HubSlot : std::uint8_t { RoomName, Bar, Room, RoomLabel, RoomMark, Menu, MenuBoard, Entry, EntryLabel, Back, BackLabel, Count };

struct HubBinding {
    std::string frame;
    HubSlot slot = HubSlot::RoomName;
    int index = 0;
};

struct HubTemplate {
    ui::Frame root;
    std::vector<HubBinding> bindings;
    ui::SolveOptions options;
    RetailGlue* glue = nullptr;
    std::function<ui::PaintImage(const std::string& ref)> image;
    decltype(ui::PaintEnv::label) label;
    float ref_height = 1200.0f;
};

class HubRoomsView {
public:
    using Pictures = std::function<ui::PaintImage(const std::string& name, int w, int h)>;

    HubRoomsView();

    void resize(int w, int h, float px_per_dp);
    void set_pictures(Pictures p);
    void set_font(console::Font f);
    void set_labels(HubLabels labels);
    void set_template(std::shared_ptr<const HubTemplate> t);

    void update(const campaign::HubRooms& model, int player, const HubViewInput& in, const HubFrame& frame);
    void loaded(std::int32_t room);
    std::vector<campaign::HubInput> take_inputs(std::int32_t tick);

    bool changed() const { return changed_; }
    void paint(const campaign::HubRooms& model, std::vector<std::uint8_t>& rgba);
    const std::vector<console::Area>& damage() const { return canvas_.damage(); }

    const std::vector<HubHot>& hots() const { return hots_; }
    std::int32_t lit() const { return lit_; }
    bool labels_shown() const { return all_; }
    bool menu_shown() const { return menu_; }
    const std::string& tooltip() const { return tip_; }
    ui::Rect bar() const { return bar_; }

private:
    struct Build;
    friend struct Build;
    struct Shape {
        std::int32_t id = 0;
        std::uint32_t unit = 0;
        bool enabled = true, fresh = false;
        std::string label, tip;
        std::vector<HubOutline> outlines;
        ui::Rect bounds;
        ui::Rect plate;
        bool operator==(const Shape& o) const;
    };

    void gather(const campaign::HubRooms& model, const HubFrame& frame);
    void rebuild(const campaign::HubRooms& model);
    int hit(float x, float y) const;
    std::int32_t object_at(float x, float y, bool touch, const HubFrame& frame) const;
    bool locate(float x, float y, bool touch, const HubFrame& frame, HubHot& out) const;
    void activate(const campaign::HubRooms& model, const HubHot& hot);
    void keys(const campaign::HubRooms& model, const HubViewInput& in);
    void send(campaign::HubAction action, std::int32_t target);
    void show_labels(double until);

    int w_ = 0, h_ = 0;
    float dp_ = 1.0f;
    Pictures pictures_;
    console::Canvas canvas_;
    HubLabels labels_;
    std::shared_ptr<const HubTemplate> template_;
    bool own_fade_ = true;

    int player_ = 0;
    std::vector<HubHot> hots_;
    std::vector<Shape> shapes_;
    ui::Rect bar_, tabs_, board_;
    float slide_ = 0, slide_end_ = 0;
    std::int32_t shown_room_ = 0;
    std::string shown_image_;
    bool image_known_ = false;
    float dark_ = 1.0f;

    bool has_focus_ = false, has_over_ = false, pressed_ok_ = false;
    HubHot focus_, over_, pressed_;
    std::int32_t lit_ = 0;
    bool menu_ = false, all_ = false;
    double all_until_ = -1.0;

    bool down_ = false, held_ = false, drag_ = false, drag_tabs_ = false, touch_ = false;
    float press_x_ = 0, press_y_ = 0, last_x_ = -1, last_y_ = -1;
    double press_ms_ = 0, still_ms_ = 0;
    std::string tip_;
    std::uint32_t revision_ = 0;
    bool dirty_ = true, changed_ = true;
    std::vector<campaign::HubInput> out_;
};

}

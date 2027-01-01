#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "omc/app/console_paint.hpp"
#include "omc/campaign/story_panels.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

class RetailGlue;

enum class StoryPicture : std::uint8_t { Image, Model, Film };

using StoryPictures = std::function<ui::PaintImage(StoryPicture kind, const std::string& name, int w, int h, double clock_ms)>;

using StoryColor = console::Color;
using StoryFont = console::Font;

enum class StoryLabel : std::uint8_t {
    Missions, Store, Research, Troops, Report, Archive, Launch, Replay, Buy, Hire, Take, Confirm, Play, Continue, New, Done, Locked,
    Bought, Hired, Taken, ShutOut, TooExpensive, Needs, NeedsPoints, Points, Objectives, Rewards, Statistics, Contact, Tech, Difficulty,
    Won, Lost, Time, Or, Empty, Choice, Count
};

using StoryLabels = std::array<std::string, std::size_t(StoryLabel::Count)>;
StoryLabels story_labels();

struct StoryViewInput {
    float x = -1.0f, y = -1.0f;
    bool down = false;
    bool touch = false;
    float wheel = 0.0f;
    bool up = false, below = false, left = false, right = false;
    bool page_up = false, page_down = false;
    bool tab = false, shift_tab = false, enter = false, escape = false;
    double clock_ms = 0.0;
};

enum class StorySlot : std::uint8_t {
    Title, Balance, Name, Place, Text, Price, Status, Picture, Contact, ContactText, ContactPicture, Tech, TechText, TechPicture,
    Objectives, Rewards, Statistics, Category, Row, RowName, RowPicture, RowPrice, RowStatus, Act, ActText, Close, Count
};

struct StoryBinding {
    std::string frame;
    StorySlot slot = StorySlot::Title;
    int index = 0;
};

struct StoryTemplate {
    ui::Frame root;
    std::vector<StoryBinding> bindings;
    ui::SolveOptions options;
    RetailGlue* glue = nullptr;
    std::function<ui::PaintImage(const std::string& ref)> image;
    decltype(ui::PaintEnv::label) label;
    float ref_height = 1200.0f;
};

struct StoryHot {
    enum class Kind : std::uint8_t { Select, Act, Level, Close };
    ui::Rect rect;
    ui::Rect clip;
    Kind kind = Kind::Select;
    std::int32_t entry = 0;
    int region = -1;
    bool enabled = true;
    std::string tip;
    std::string frame;
};

class StoryPanelsView {
public:
    StoryPanelsView();

    void resize(int w, int h, float px_per_dp);
    void set_pictures(StoryPictures p);
    void set_font(StoryFont f);
    void set_labels(StoryLabels labels);
    void set_template(campaign::StoryPanel panel, std::shared_ptr<const StoryTemplate> t);
    void set_backdrop(bool own);

    void update(const campaign::StoryPanels& model, int player, campaign::StoryPanel panel, const StoryViewInput& in);
    std::vector<campaign::StoryInput> take_inputs(std::int32_t tick);

    bool changed() const { return changed_; }
    void paint(const campaign::StoryPanels& model, std::vector<std::uint8_t>& rgba);

    const std::vector<console::Area>& damage() const { return canvas_.damage(); }
    void set_threads(int n) { canvas_.set_threads(n); }

    const std::vector<StoryHot>& hots() const { return hots_; }
    std::int32_t shown() const { return shown_; }
    int difficulty() const { return difficulty_; }
    float scroll(int region) const { return region >= 0 && region < kRegions ? scroll_[std::size_t(region)] : 0.0f; }
    float scroll_end(int region) const { return region >= 0 && region < kRegions ? end_[std::size_t(region)] : 0.0f; }
    const std::string& tooltip() const { return tip_; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    static constexpr int kRegions = 2;
    struct Build;
    friend struct Build;
    struct Pending {
        std::int32_t entry = 0;
        std::int32_t before = 0;
    };

    void rebuild(const campaign::StoryPanels& model);
    void pick(const campaign::StoryPanels& model);
    int hit(float x, float y, bool touch) const;
    int region_at(float x, float y) const;
    void activate(const campaign::StoryPanels& model, const StoryHot& hot);
    void act(const campaign::StoryPanels& model);
    void choose(const campaign::StoryPanels& model, std::int32_t entry);
    void keys(const campaign::StoryPanels& model, const StoryViewInput& in);
    void reveal(std::int32_t entry);
    void send(campaign::StoryAction action, std::int32_t entry, std::int32_t value);

    int w_ = 0, h_ = 0;
    float dp_ = 1.0f;
    StoryPictures pictures_;
    console::Canvas canvas_;
    StoryLabels labels_;
    std::array<std::shared_ptr<const StoryTemplate>, std::size_t(campaign::StoryPanel::Count)> templates_;
    bool backdrop_ = true;

    int player_ = -1;
    campaign::StoryPanel panel_ = campaign::StoryPanel::Missions;
    std::int32_t shown_ = 0, category_ = 0, asked_ = 0;
    Pending pending_, pending_category_;
    int difficulty_ = 0;
    std::int32_t difficulty_of_ = 0;
    std::vector<StoryHot> hots_;
    std::array<ui::Rect, kRegions> regions_{};
    std::array<float, kRegions> scroll_{};
    std::array<float, kRegions> end_{};
    std::array<float, kRegions> glide_{};
    int template_first_ = 0;

    int hover_ = -1, focus_ = -1;
    bool down_ = false, drag_ = false, held_ = false, touch_ = false, pressed_ok_ = false;
    StoryHot pressed_;
    int drag_region_ = -1;
    float press_x_ = 0, press_y_ = 0, last_x_ = -1, last_y_ = -1;
    double press_ms_ = 0, still_ms_ = 0, clock_ = 0;
    std::string tip_;

    std::uint32_t revision_ = 0;
    bool dirty_ = true, changed_ = true, moving_ = false;
    std::vector<campaign::StoryInput> out_;
};

}

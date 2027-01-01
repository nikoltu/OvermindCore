#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::render {
struct InputState;
}

namespace omc::app {

struct MissionHooks;
class RetailGlue;

bool tech_pages_old();

enum class TechKind { None, Tree, Glossary };

struct TechAsk {
    RetailGlue& glue;
    const data::Catalog& cat;
    const sim::World& world;
    const MissionHooks& hooks;
    int player = 0;
    int race = 0;
    std::uint32_t view_w = 0, view_h = 0;
};

class TechPages {
public:
    struct Entry {
        TechKind kind = TechKind::None;
        std::string race;
        ui::Rect rect;
    };
    struct Building {
        std::string id;
        bool shown = false, disabled = false;
        int units = 0;
        ui::Rect rect;
    };
    struct Tip {
        std::string group, text;
        ui::Rect rect;
    };
    struct Row {
        std::string unit;
        ui::Rect rect;
    };

    bool take(const render::InputState& in);
    bool back();
    void leave();
    bool stands() const { return open_.kind != TechKind::None; }
    bool settle(const TechAsk& ask);
    void draw(const TechAsk& ask, std::vector<std::uint8_t>& out);

    float above(const ui::Rect& area) const;

    const Entry& open() const { return open_; }
    const std::vector<Entry>& entries() const { return entries_; }
    const std::vector<Building>& buildings() const { return buildings_; }
    const std::vector<std::string>& lines() const { return lines_; }
    const std::vector<Row>& rows() const { return rows_; }
    const std::string& unit() const { return unit_; }
    const std::vector<Tip>& tips() const { return tips_; }
    const Tip* tip() const { return tip_at_ < tips_.size() ? &tips_[tip_at_] : nullptr; }

private:
    void draw_names(const TechAsk& ask, std::vector<std::uint8_t>& out);
    void draw_tree(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out);
    void draw_glossary(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out);
    bool draw_glossary_frames(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out);
    ui::PaintImage model_picture(const TechAsk& ask, int w, int h);
    void show(TechKind kind, const std::string& race);
    void move(const render::InputState& in);

    struct Shot {
        std::string unit;
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        double at_ms = -1.0;
    };

    Entry open_;
    std::vector<Entry> entries_;
    std::vector<Building> buildings_;
    std::vector<std::string> lines_;
    std::vector<Row> rows_;
    std::string unit_;
    int first_ = 0, from_ = 0;
    float drag_y_ = -1.0f, pitch_ = 0.0f;
    bool more_ = false;
    std::vector<Tip> tips_;
    std::size_t tip_at_ = std::size_t(-1);
    Shot shot_;
};

}

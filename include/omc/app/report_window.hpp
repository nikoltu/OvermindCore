#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/kept_paint.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/campaign/story_panels.hpp"

namespace omc::app {

struct ReportWindowAct {
    enum class Kind : std::uint8_t { None, Select, Play, Close };
    Kind kind = Kind::None;
    std::int32_t entry = 0;
    int difficulty = 0;
};

struct ReportAward {
    std::string name, text, icon;
    int points = 0;
    bool earned = false;
};

using ReportAwards = std::function<ReportAward(const std::string& id)>;

class ReportWindow {
public:
    static constexpr int kLevels = 4, kAwards = 3;

    static bool old();
    static std::vector<std::int32_t> rows(const campaign::StoryPanels& model);
    static std::pair<int, int> count(const campaign::StoryPanels& model);

    void set_awards(ReportAwards awards) { awards_ = std::move(awards); }
    ReportWindowAct step(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in);
    bool paint(RetailGlue& glue, const campaign::StoryPanels& model, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);
    void close();

private:
    void draw(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const;

    KeptPaint kept_;
    enum class Spot : std::uint8_t { None, Row, Level, Scene, Rail, Close };
    struct Hot {
        ui::Rect rect;
        Spot spot = Spot::None;
        std::int32_t entry = 0;
        std::string owner;
        bool on = false;
    };

    bool arrange(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    bool arrange_whole(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    struct Page {
        std::vector<std::int32_t> rows;
        std::int32_t chosen = 0;
        int first = 0, page = 1;
        std::vector<ReportAward> awards;
    };
    Page page_now(const campaign::StoryPanels& model) const;
    static void edit(RetailGlue& glue, RetailGlue::Scene& scene, ui::Frame& root, const campaign::StoryPanels& model, const Page& at);
    static void edit_rows(RetailGlue& glue, RetailGlue::Scene& scene, ui::Frame& root, const campaign::StoryPanels& model, const Page& at);
    static void edit_awards(RetailGlue& glue, ui::Frame& root, const Page& at);
    static void edit_levels(RetailGlue& glue, ui::Frame& root, const campaign::StoryEntry& e);
    void scroll_to(int first);
    const Hot* under(float x, float y) const;

    ReportAwards awards_;
    RetailGlue::Scene scene_;
    std::vector<std::int32_t> rows_;
    std::map<std::size_t, std::uint32_t> inks_;
    std::map<std::size_t, float> line_of_, dim_;
    std::string tag_;
    std::vector<Hot> hots_;
    Hot pressed_, hover_;
    std::int32_t chosen_ = 0, shown_ = 0;
    int first_ = 0, page_ = 1;
    float drag_y_ = 0.0f;
    int drag_first_ = 0;
    bool down_ = false, closable_ = true, dragged_ = false;
};

}

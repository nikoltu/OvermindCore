#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/kept_paint.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/window_film.hpp"
#include "omc/campaign/story_panels.hpp"

namespace omc::app {

struct StoreWindowAct {
    enum class Kind : std::uint8_t { None, Select, Buy, Close };
    Kind kind = Kind::None;
    std::int32_t entry = 0;
};

struct StoreWindowShelf {
    struct Tab {
        std::string name;
        std::int32_t slot = 0;
        std::vector<std::int32_t> groups;
    };
    std::vector<Tab> tabs;
    int open = 0;
    std::int32_t item = 0;
};

class StoreWindow {
public:
    static constexpr int kTabs = 8, kGroups = 5, kItems = 2;

    static bool old();
    static std::vector<std::pair<int, std::string>> models(const campaign::StoryPanels& model);
    static StoreWindowShelf shelf(const campaign::StoryPanels& model);
    static std::string film_of(const campaign::StoryPanels& model, std::int32_t item);
    static const char* tint_of(campaign::StoryAccess access, bool chosen);

    StoreWindowAct step(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in);
    bool paint(RetailGlue& glue, const campaign::StoryPanels& model, const PlanetPictures& pictures, std::vector<std::uint8_t>& out,
               std::uint32_t w, std::uint32_t h);
    void set_film_sound(video::FilmSound::Access access) { film_sound_ = std::move(access); }
    void close();

private:
    void draw(RetailGlue& glue, const campaign::StoryPanels& model, const std::vector<ui::PaintImage>& images, const ui::PaintImage& film,
              std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const;
    enum class Spot : std::uint8_t { None, Tab, Item, Buy, Close, Group };
    struct Hot {
        ui::Rect rect;
        Spot spot = Spot::None;
        std::int32_t entry = 0;
        std::string owner;
        bool on = false;
    };
    struct Shot {
        std::size_t frame = 0;
        PlanetPicture kind = PlanetPicture::Unit;
        std::string link;
    };

    bool arrange(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    bool arrange_whole(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    static void edit(RetailGlue& glue, ui::Frame& root, const campaign::StoryPanels& model, const StoreWindowShelf& shelf);
    static void edit_group(RetailGlue& glue, ui::Frame& group, const campaign::StoryPanels& model, const StoreWindowShelf& shelf, std::int32_t id);
    const Hot* under(float x, float y) const;
    void hold(const campaign::StoryPanels& model);

    RetailGlue::Scene scene_;
    StoreWindowShelf shelf_;
    std::string tag_;
    std::vector<Hot> hots_;
    std::vector<Shot> shots_;
    std::unique_ptr<WindowFilm> film_;
    KeptPaint kept_;
    video::FilmSound::Access film_sound_;
    std::size_t field_ = 0;
    ui::Rect field_box_;
    double clock_ms_ = 0.0;
    Hot pressed_, hover_, tapped_;
    float x_ = 0.0f, y_ = 0.0f;
    double press_ms_ = 0.0;
    bool held_ = false, down_ = false, usable_ = false, closable_ = true;
};

}

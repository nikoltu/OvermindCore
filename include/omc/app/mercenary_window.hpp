#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/kept_paint.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/window_film.hpp"
#include "omc/campaign/story_panels.hpp"

namespace omc::app {

struct MercenaryWindowAct {
    enum class Kind : std::uint8_t { None, Select, Buy, Close };
    Kind kind = Kind::None;
    std::int32_t entry = 0;
};

struct MercenaryWindowShelf {
    enum class State : std::uint8_t { Empty, Locked, New, Open, TooExpensive, Hired };
    struct Slot {
        std::int32_t id = 0;
        State state = State::Empty;
        bool still = false;
    };
    std::vector<Slot> slots;
    std::int32_t item = 0;
    bool buys = false;
};

class MercenaryWindow {
public:
    static constexpr int kSlots = 8;

    static bool old();
    static std::vector<std::pair<int, std::string>> models(const campaign::StoryPanels& model);
    static MercenaryWindowShelf shelf(const campaign::StoryPanels& model);

    MercenaryWindowAct step(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in);
    bool paint(RetailGlue& glue, const campaign::StoryPanels& model, const PlanetPictures& pictures, std::vector<std::uint8_t>& out,
               std::uint32_t w, std::uint32_t h);
    void close();
    void set_film_sound(video::FilmSound::Access access) { film_sound_ = std::move(access); }

private:
    enum class Spot : std::uint8_t { None, Card, Buy, Close };
    struct Hot {
        ui::Rect rect;
        Spot spot = Spot::None;
        std::int32_t entry = 0;
        std::string owner;
        bool on = false;
    };
    struct Shot {
        std::size_t frame = 0;
        std::string link;
    };
    struct Title {
        std::size_t frame = 0;
        std::string owner;
        bool hover = false;
    };

    bool arrange(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    bool arrange_whole(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    static void edit(RetailGlue& glue, ui::Frame& root, const campaign::StoryPanels& model, const MercenaryWindowShelf& shelf);
    static void edit_card(ui::Frame& card, const campaign::StoryPanels& model, const MercenaryWindowShelf::Slot& slot);
    void draw(RetailGlue& glue, const std::vector<ui::PaintImage>& images, const ui::PaintImage& film, std::vector<std::uint8_t>& out, std::uint32_t w,
              std::uint32_t h) const;
    const Hot* under(float x, float y) const;

    RetailGlue::Scene scene_;
    MercenaryWindowShelf shelf_;
    std::string tag_;
    std::vector<Hot> hots_;
    std::vector<Shot> shots_;
    struct Told {
        std::size_t frame = 0;
        std::vector<PanelRun> runs;
    };
    std::vector<Told> texts_;
    std::map<std::size_t, std::uint32_t> inks_;
    std::vector<Title> titles_;
    Hot pressed_, hover_;
    bool down_ = false, closable_ = true;
    std::unique_ptr<WindowFilm> film_;
    video::FilmSound::Access film_sound_;
    KeptPaint kept_;
    std::size_t field_ = 0;
    ui::Rect field_box_;
    double clock_ms_ = 0.0;
    ui::Rect still_box_;
    std::string still_;
};

}

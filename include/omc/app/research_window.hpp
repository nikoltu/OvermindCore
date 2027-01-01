#pragma once

#include <cstdint>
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

struct ResearchWindowAct {
    enum class Kind : std::uint8_t { None, Select, Question, Buy, Close };
    Kind kind = Kind::None;
    std::int32_t entry = 0;
};

struct ResearchWindowShelf {
    struct Option {
        std::int32_t id = 0;
        int seat = 0;
        campaign::StoryAccess access = campaign::StoryAccess::Locked;
    };
    struct Tier {
        std::int32_t id = 0;
        int seat = 0;
        std::int32_t need = 0;
        bool reached = false, open = false;
        std::vector<Option> options;
    };
    struct Track {
        std::int32_t id = 0;
        int seat = 0;
        std::int32_t level = 0;
        int lit = 0;
        std::vector<Tier> tiers;
    };
    std::vector<Track> tracks;
    std::int32_t item = 0;
    bool buys = false, asks = false;

    const Track* track_at(int seat) const;
    int side_of(std::int32_t option) const;
    static const Tier* tier_at(const Track& track, int seat);
    static const Option* option_at(const Tier& tier, int seat);
};

class ResearchWindow {
public:
    static constexpr const char* kAsk = "|ask";
    static constexpr int kTracks = 2, kTiers = 5, kOptions = 2, kLevels = 25;

    static bool old();
    static ResearchWindowShelf shelf(const campaign::StoryPanels& model);
    static std::string counted(const std::string& words, std::int32_t n);

    ResearchWindowAct step(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in);
    bool paint(RetailGlue& glue, const campaign::StoryPanels& model, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);
    void close();
    void set_film_sound(video::FilmSound::Access access) { film_sound_ = std::move(access); }

private:
    enum class Spot : std::uint8_t { None, Item, Buy, Close, Yes, No };
    struct Hot {
        ui::Rect rect;
        Spot spot = Spot::None;
        std::int32_t entry = 0;
        std::string owner;
        bool on = false;
    };

    bool arrange(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    bool arrange_whole(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    bool arrange_question(RetailGlue& glue, const campaign::StoryPanels& model, std::uint32_t w, std::uint32_t h);
    static void edit(RetailGlue& glue, ui::Frame& root, const campaign::StoryPanels& model, const ResearchWindowShelf& shelf);
    static void edit_track(RetailGlue& glue, ui::Frame& frame, const campaign::StoryPanels& model, const ResearchWindowShelf::Track& track);
    bool asks() const { return asking_ && question_tag_ == tag_ + kAsk; }
    void draw(RetailGlue& glue, const RetailGlue::Scene& scene, bool covered, const ui::PaintImage& film, std::vector<std::uint8_t>& out, std::uint32_t w,
              std::uint32_t h) const;
    const Hot* under(float x, float y) const;

    RetailGlue::Scene scene_, question_;
    ResearchWindowShelf shelf_;
    std::string tag_, question_tag_;
    std::vector<Hot> hots_, answers_;
    std::vector<PanelRun> told_;
    Hot pressed_, hover_, tapped_;
    float x_ = 0.0f, y_ = 0.0f;
    std::int32_t asking_ = 0;
    bool down_ = false, closable_ = true;
    std::unique_ptr<WindowFilm> film_;
    video::FilmSound::Access film_sound_;
    KeptPaint kept_;
    std::size_t field_ = 0;
    ui::Rect field_box_;
    double clock_ms_ = 0.0;
};

}

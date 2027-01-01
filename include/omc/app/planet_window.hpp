#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/kept_paint.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

enum class PlanetPicture : std::uint8_t { Planet, Icon, Contact, Unit };

using PlanetPictures = std::function<ui::PaintImage(PlanetPicture kind, const std::string& link, int w, int h)>;

struct PlanetWindowInput {
    float x = -1.0f, y = -1.0f;
    bool down = false;
    bool enter = false, escape = false;
    std::vector<std::string> keys;
    double clock_ms = 0.0;
    float wheel = 0.0f;
};

bool window_keys_old();
bool window_held_old();

struct PlanetWindowAct {
    enum class Kind : std::uint8_t { None, Select, Launch, Contact, Close };
    Kind kind = Kind::None;
    int planet = 0;
};

struct PlanetShelf {
    std::vector<std::size_t> shown;
    int first = 0;
    int on_page = 0;
    bool before = false, after = false;
};

class PlanetWindow {
public:
    using Panel = campaign::MissionScript::PlanetPanel;
    using Planet = campaign::MissionScript::Planet;

    static constexpr int kPage = 4;

    static bool old();
    static PlanetShelf shelf(const Panel& panel, int first, bool follow);
    static void tint(std::vector<std::uint8_t>& rgba, std::uint32_t rgb);
    static int turned(const Panel& panel, int first, int way);

    PlanetWindowAct step(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in);
    bool paint(RetailGlue& glue, const Panel& panel, const PlanetPictures& pictures, std::vector<std::uint8_t>& out, std::uint32_t w,
               std::uint32_t h, const KeptPaint::Draw& over = {});
    void close();

    int difficulty() const { return difficulty_; }
    void set_difficulty(int level) { difficulty_ = level; }
    bool menu_open() const { return menu_; }
    void subtitle(RetailGlue& glue, const std::string& speaker, const std::string& text, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const;
    ui::Rect place(const std::string& name) const;
    long long painted() const { return kept_.painted(); }

private:
    enum class Spot : std::uint8_t { None, Launch, Contact, Close, Difficulty, Level, Planet, Before, After };
    struct Hot {
        ui::Rect rect;
        Spot spot = Spot::None;
        int value = 0;
        std::string owner;
    };
    struct Shot {
        std::size_t frame = 0;
        PlanetPicture kind = PlanetPicture::Planet;
        std::string link;
    };

    struct Tip {
        ui::Rect rect;
        std::string text;
    };

    void gather_tips(RetailGlue& glue, const Panel& panel);
    void draw_tip(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const;
    bool arrange(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h);
    bool arrange_whole(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h);
    const Hot* under(float x, float y) const;
    ui::Rect menu_rect() const;
    float menu_item() const;
    const Tip* tip_at(float x, float y) const;

    void draw(RetailGlue& glue, const Panel& panel, const std::vector<ui::PaintImage>& images, std::vector<std::uint8_t>& out, std::uint32_t w,
              std::uint32_t h);

    KeptPaint kept_;
    RetailGlue::Scene scene_;
    std::string tag_;
    std::vector<Hot> hots_;
    std::vector<Shot> shots_;
    std::vector<Tip> tips_;
    std::string tapped_;
    float x_ = -1.0f, y_ = -1.0f;
    PlanetShelf shelf_;
    int first_ = 0;
    int followed_ = 0;
    int difficulty_ = 2;
    bool menu_ = false;
    bool down_ = false;
    Hot pressed_;
    Hot hover_;
    double clock_ms_ = 0.0;
};

}

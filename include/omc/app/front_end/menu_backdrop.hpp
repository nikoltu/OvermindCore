#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/glue_backdrop.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_scale.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::app {

class MenuAhead;
class MenuBackdropWorker;

struct MenuPainter {
    casc::Storage& store;
    data::Catalog& cat;
    shell::UiState& ui;
    shell::ShellPager& pager;
    const ShellFx& fx;
    const std::unique_ptr<RetailGlue>& retail;
    ScreenId top;
    double clock_ms;
    double act_ms;
    std::function<shell::ShellPage(std::uint32_t, std::uint32_t)> page;
    std::function<bool(std::uint32_t, std::uint32_t, const shell::Rect*, std::vector<std::uint8_t>&, std::vector<shell::Control>*)> paint;
    std::function<std::string()> signature;
};

struct MenuBackdrop {
    MenuBackdrop();
    ~MenuBackdrop();
    MenuBackdrop(const MenuBackdrop&) = delete;
    MenuBackdrop& operator=(const MenuBackdrop&) = delete;

    bool paint(std::uint32_t view_w, std::uint32_t view_h, const MenuPainter& menu);
    bool ready(const MenuPainter& menu);
    static bool turns(ScreenId from, ScreenId to);
    void drop_coming();
    void leave();
    void stop();
    void want(const std::string& path, std::uint32_t w, std::uint32_t h);
    bool failed(const std::string& path) const;
    bool front_marker();
    const GlueBackdrop::Frame* frame(casc::Storage& store, MeleeModels& models, const RetailGlue::Backdrop& b, std::uint32_t w, std::uint32_t h, double clock_ms);
    bool ahead_open(double clock_ms) const;
    bool warm_due(casc::Storage& store, RetailGlue* retail, double clock_ms);
    bool open_ahead(casc::Storage& store, RetailGlue* retail);
    static std::vector<ScreenId> targets(ScreenId from, std::vector<shell::Control> controls);

    MeleeGame::PortraitRenderer renderer;
    std::function<void()> release;
    std::string layer_sig, layer_path;
    double layer_walk_ms = -1.0e9;
    long long layer_step = -1;
    std::uint32_t layer_w = 0, layer_h = 0;
    int layer_idle_frames = 0;
    bool layer_moved = false, layer_front_seen = false, layer_settle = false;
    bool layer_shown = false, held = false, warmed = false;
    double held_ms = 0.0, layer_shown_ms = 0.0;
    struct Coming {
        ScreenRouter router;
        double since_ms = 0.0;
        bool lobby_open = false;
    };
    std::optional<ScreenRouter> shown;
    std::optional<Coming> coming;
    std::string next_path;
    std::vector<shell::Control> layer_controls;
    int next_top = -1;
    bool room_warmed = false;
    std::size_t room_seen = 0;
    std::vector<std::pair<int, std::string>> room_models;
    bool turning = false;
    static constexpr double kLongestHoldMs = 5000.0;
    std::unique_ptr<MenuAhead> ahead;
    std::vector<ui::PaintRect> layer_wait;
    ui::PaintRect layer_page_at;
    std::string layer_scroll;
    int layer_top = -1, layer_share_run = 0;
    std::vector<std::uint8_t> layer_page, layer_front;
    std::vector<std::uint8_t>* layer_target = nullptr;
    std::vector<std::uint8_t>* layer_front_target = nullptr;
    std::unique_ptr<MenuBackdropWorker> worker;
    std::string cutscene;
    GlueBackdrop::SceneRenderer scene_renderer;
    std::unique_ptr<GlueBackdrop> glue;
    std::map<std::string, RetailGlue::Backdrop> screen_backdrops;

private:
    void feed(casc::Storage& store, data::Catalog& cat, double clock_ms);
    bool layer_pass(const MenuPainter& menu, const ui::PaintRect& rect, bool probe);
    bool back_missing(const std::string& path) const;
    void verify_layers(const MenuPainter& menu, const ui::PaintRect& all);
};

}

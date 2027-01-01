#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/ui_page.hpp"
#include "omc/campaign/portraits.hpp"

namespace omc::app {

struct PortraitShot {
    std::int32_t portrait = 0;
    std::int32_t load_serial = 0;
    std::string model, camera, light, animation;
    bool animation_loops = true, talking = false, shown = false;
    double animation_seconds = 0.0;
    std::string base{};
    bool holds = false, base_holds = false;
    double base_seconds = 0.0;
    std::uint32_t w = 0, h = 0;
};

struct PortraitRenderer {
    virtual ~PortraitRenderer() = default;
    virtual ui::PaintImage picture(const PortraitShot& shot, bool& failed) = 0;
};

struct PortraitsHost {
    std::function<ui::PaintImage(const std::string& ref)> image;
    std::function<ui::PaintImage(std::int32_t portrait, const campaign::DialogFilm& film, double seconds, float gain)> film;
    std::function<bool(std::int32_t portrait)> film_failed;
    std::function<void(const campaign::PortraitReport&)> send;
    std::function<void(std::int32_t channel, const ui::PaintImage& picture)> surface;
    std::function<void(std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h)> over;
    std::function<bool(std::int32_t portrait)> awaited;
    std::function<void(std::int32_t portrait)> loaded;
    PortraitRenderer* renderer = nullptr;
    double seconds_per_tick = 0.0;
};

class PortraitsView {
public:
    PortraitsView(int player, PortraitsHost host) : player_(player), host_(std::move(host)) {}
    void draw(const campaign::Portraits& portraits, double tick, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h);
    ui::Rect rect(std::int32_t portrait) const;

private:
    int player_ = 0;
    PortraitsHost host_;
    std::map<std::int32_t, ui::Rect> rects_;
    struct Sent {
        std::int32_t serial = 0;
        double tick = 0.0;
    };
    std::map<std::int32_t, Sent> reported_;
    std::map<std::int32_t, int> told_;
};

}

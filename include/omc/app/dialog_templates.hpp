#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/portraits_view.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/campaign/dialog_system.hpp"
#include "omc/ui/layout_anim.hpp"

namespace omc::app {

class DialogTemplates {
public:
    using Parts = std::vector<const campaign::DialogItem*>;

    struct Moment {
        double ms = 0.0;
        std::int64_t tick = 0;
        float alpha = 1.0f;
        std::int32_t hover = 0, press = 0;
        float scale = 0.0f;
    };

    struct Typed {
        std::int32_t item = 0;
        std::string text;
    };

    explicit DialogTemplates(std::function<RetailGlue*()> glue) : glue_(std::move(glue)) {}

    std::function<ui::PaintImage(const PortraitShot& shot)> picture;
    std::function<ui::PaintImage(const std::string& file, std::uint32_t w, std::uint32_t h, double ms)> scene;

    std::function<void(const std::string& sound)> sound;

    static Parts parts_of(const campaign::DialogSystem& dialogs, const campaign::DialogItem& root);

    campaign::DialogSize natural(const std::string& look);
    bool arrange(const Parts& parts, const ui::Rect& at, int player, std::uint32_t w, std::uint32_t h, std::map<std::int32_t, ui::Rect>& rects,
                 const Typed& typed);
    bool worded(std::int32_t root, std::size_t part) const;
    void paint(const Parts& parts, int player, const Moment& now, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h);
    std::string click_sound(const campaign::DialogSystem& dialogs, std::int32_t item);
    bool stopped(const campaign::DialogSystem& dialogs, std::int32_t item) const;
    void forget() { shown_.clear(); }
    void keep(const campaign::DialogSystem& dialogs);

private:
    struct Shown {
        std::string tag;
        RetailGlue::Scene scene;
        std::vector<int> frames;
        ui::LayoutAnimator anim;
        double since_ms = -1.0;
        std::map<std::int32_t, bool> hovered;
        bool bound = false, used = true;
    };

    struct Named {
        std::string model, camera, click, scene;
    };

    RetailGlue* glue();
    const std::map<std::string, Named>& named(const std::string& look);
    bool one_state(RetailGlue& glue, const std::string& ref);

    std::function<RetailGlue*()> glue_;
    RetailGlue* last_ = nullptr;
    std::map<std::string, campaign::DialogSize> sizes_;
    std::map<std::string, std::map<std::string, Named>> named_;
    std::map<std::string, std::int32_t> shots_;
    std::map<std::string, bool> one_state_;
    std::map<std::int32_t, Shown> shown_;
};

}

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/drawn_body.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/campaign/text_tags.hpp"

namespace omc::app {

struct TextTagHost {
    UiPageHost page;
    std::function<bool(double x, double y, double z, float& px, float& py)> to_screen;
    std::function<bool(std::uint32_t unit, const std::string& attach, double& x, double& y, double& z)> unit;
};

void draw_text_tags(const campaign::TextTags& tags, const TextTagHost& host, int player, double tick, std::vector<std::uint8_t>& rgba,
                    std::uint32_t view_w, std::uint32_t view_h,
                    const std::map<std::int32_t, campaign::TextTagLook>* looks = nullptr, std::vector<LabelBox>* boxes = nullptr);

}

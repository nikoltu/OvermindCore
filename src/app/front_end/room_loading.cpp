#include <cstring>
#include <exception>

#include "omc/app/front_end/campaign_flow.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/casc/storage.hpp"
#include "omc/formats/map_info.hpp"

namespace omc::app {

namespace {

std::string loading_picture(const std::vector<std::uint8_t>& info, campaign::LoadingText& place) {
    std::size_t at = formats::kMapInfoStringsOffset;
    if (info.size() <= at) return {};
    if (info[at - 1] != 0) --at;
    const auto word = [&](std::string& out) {
        out.clear();
        while (at < info.size() && info[at]) out.push_back(char(info[at++]));
        return at++ < info.size();
    };
    std::string skipped, picture;
    if (!word(skipped) || !word(skipped)) return {};
    at += 24;
    if (at >= info.size() || !word(picture)) return {};
    for (char& c : picture)
        if (c == '\\') c = '/';
    const auto number = [&](std::size_t from, int bytes) {
        std::uint32_t v = 0;
        for (int k = 0; k < bytes && from + std::size_t(k) < info.size(); ++k) v |= std::uint32_t(info[from + std::size_t(k)]) << (8 * k);
        return v;
    };
    const std::size_t fields = at + 2 + number(at, 2);
    if (fields + 24 <= info.size() && number(fields + 4, 4) == 0) {
        place.x = int(number(fields + 8, 4));
        place.y = int(number(fields + 12, 4));
        place.w = int(number(fields + 16, 4));
        place.h = int(number(fields + 20, 4));
    }
    return picture.size() > 4 && picture.find('.') != std::string::npos ? picture : std::string();
}

std::string styled_part(const std::string& text, const char* style, std::size_t& end) {
    const std::size_t open = text.find(std::string("<s val=\"") + style);
    if (open == std::string::npos) return {};
    const std::size_t from = text.find('>', open), to = text.find("</s>", open);
    if (from == std::string::npos || to == std::string::npos || to < from) return {};
    end = to + 4;
    return text.substr(from + 1, to - from - 1);
}

}

std::optional<campaign::MissionInfo> room_loading_page(const casc::Storage& store, const std::string& map_path) {
    campaign::MissionInfo page;
    page.map_path = map_path;
    std::string root = map_path;
    while (!root.empty() && root.back() == '/') root.pop_back();
    try {
        page.loading_image = loading_picture(store.read_by_name(root + "/MapInfo"), page.loading_text);
    } catch (const std::exception&) {
    }
    if (page.loading_image.empty()) return std::nullopt;
    try {
        const auto strings = campaign::parse_trigger_strings(store.read_by_name(root + "/enus.sc2data/LocalizedData/GameStrings.txt"));
        if (const auto body = strings.find("LoadingScreen/TextBody"); body != strings.end()) {
            page.loading_text.text = body->second;
            std::size_t rest = 0;
            page.title = styled_part(body->second, "LoadingScreenTitle", rest);
            page.summary = body->second.substr(rest);
            while (page.summary.compare(0, 4, "<n/>") == 0) page.summary.erase(0, 4);
        }
    } catch (const std::exception&) {
    }
    return page;
}

campaign::MissionInfo next_loading_page(campaign::MissionInfo page, const campaign::MissionScript::Transition& script,
                                        const campaign::LoadingLayout& layout) {
    const bool pictured = !script.loading_image.empty() && !campaign::native_switch("OMC_LOADING_PLANET_OLD") &&
                          !campaign::native_switch("OMC_LOADING_HEADING_OLD");
    if (pictured) {
        campaign::MissionInfo own;
        own.map_path = page.map_path;
        page = std::move(own);
    }
    if (page.loading_image.empty()) {
        page.loading_image = script.loading_image;
        for (char& c : page.loading_image)
            if (c == '\\') c = '/';
    }
    const bool headed = !(script.loading_title.empty() && script.loading_subtitle.empty()) && !campaign::native_switch("OMC_LOADING_HEADING_OLD");
    if (headed) {
        page.title = script.loading_title;
        page.subtitle = script.loading_subtitle;
        page.summary = page.loading_text.text = script.loading_body;
    }
    if (page.title.empty()) page.title = script.loading_title;
    if (page.subtitle.empty()) page.subtitle = script.loading_subtitle;
    if (page.summary.empty()) page.summary = script.loading_body;
    page.loading_scale = layout.image_scale;
    if (layout.placed) {
        campaign::LoadingText& t = page.loading_text;
        if (!script.loading_body.empty()) t.text = script.loading_body;
        else if (t.text.empty() && !headed) t.text = page.summary;
        t.anchor = layout.anchor;
        t.x = layout.x;
        t.y = layout.y;
        t.w = layout.w;
        t.h = layout.h;
    }
    return page;
}

}

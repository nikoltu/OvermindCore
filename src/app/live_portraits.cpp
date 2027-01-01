#include "omc/app/live_portraits.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/platform/app_host.hpp"

namespace omc::app {

std::size_t LivePortraits::bytes() const {
    std::size_t sum = 0;
    for (const LivePortrait& p : all_) sum += std::size_t(p.w) * p.h * 4;
    return sum;
}

LivePortrait& LivePortraits::at(const std::string& key, std::uint32_t w, std::uint32_t h, double now_ms, bool& fresh) {
    static const bool one = std::getenv("OMC_PORTRAIT_STORE_OLD") != nullptr;
    const auto same = [&](const LivePortrait& p) { return p.key == key; };
    auto it = std::find_if(all_.begin(), all_.end(), [&](const LivePortrait& p) { return same(p) && ((p.w == w && p.h == h) || one); });
    fresh = std::find_if(all_.begin(), all_.end(), same) == all_.end();
    if (it == all_.end()) {
        LivePortrait made;
        made.key = key;
        if (const auto other = std::find_if(all_.begin(), all_.end(), same); other != all_.end()) made.start_ms = other->start_ms;
        if (one) all_.clear();
        all_.push_back(std::move(made));
        it = std::prev(all_.end());
    }
    if (it->w != w || it->h != h) {
        it->w = w;
        it->h = h;
        it->drawn_ms = -1.0;
        it->picture.clear();
    }
    it->asked_ms = now_ms;
    std::rotate(it, it + 1, all_.end());
    const std::size_t room = omc::platform::host_mobile() ? kSmallBytes : kBytes;
    while (all_.size() > 1 && (bytes() > room || now_ms - all_.front().asked_ms > kKeptMs || all_.front().asked_ms > now_ms)) all_.erase(all_.begin());
    return all_.back();
}

static bool face_old() { return campaign::native_switch("OMC_PORTRAIT_FACE_OLD"); }

bool face_comes(const MissionPortraitImage& image) { return image.loading && !face_old(); }

ui::PaintImage KeptFaces::take(std::int32_t place, const std::string& who, MissionPortraitImage image) {
    Face& face = faces_[place];
    if (image.ok()) face = {who, std::move(image)};
    else if (face.who != who && !face_old()) face = {};
    if (!face.image.ok()) return {};
    return {face.image.w, face.image.h, &face.image.rgba};
}

}

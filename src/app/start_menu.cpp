#include <algorithm>
#include <atomic>
#include <exception>

#include "omc/app/front_end.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/start_maps.hpp"
#include "omc/app/ui_layout_source.hpp"

namespace omc::app {

namespace {

struct FirstScene {
    const char* path;
    std::vector<std::string> show;
    bool art;
};

const std::vector<FirstScene>& first_scenes() {
    static const std::vector<FirstScene> list{
        {"ScreenNavigationSC2/ScreenNavigationSC2", {}, true},
        {"ScreenForegroundSC2/ScreenForegroundSC2", {}, true},
        {"ScreenHome/ScreenHome", {"LandingScreen", "HomeLogo"}, true},
        {"StandardBattlenetTemplates/HomeScreenLogo", {}, true},
        {"CoopMutatorAdvertisementFrame/CoopMutatorAdvertisementFrameTemplate", {}, true},
        {"StandardBattlenetTemplates/BattlenetStandardButtonTemplate", {}, false},
        {"StandardBattlenetTemplates/BattlenetAlternateButtonTemplate", {}, false},
        {"StandardBattlenetTemplates/BattlenetSmallButtonTemplate", {}, false},
        {"StandardBattlenetTemplates/BattlenetMediumButtonTemplate", {}, false},
        {"StandardBattlenetTemplates/BattlenetStandardContentContainerTemplate", {}, false},
    };
    return list;
}

}

void RetailGlue::prepare(std::uint32_t view_w, std::uint32_t view_h, const Tick& tick) {
    if (switched_off() || !view_w || !view_h) return;
    std::atomic<bool> go{true};
    layout_namespace(store_, kCoreLayoutRoot, ui::ConstScope{}, [&](int done, int total) {
        if (!tick(0.6f * float(done) / float(std::max(1, total)))) go.store(false);
    });
    if (!go.load() || !ready() || !tick(0.7f)) return;
    std::vector<std::string> art;
    const std::vector<FirstScene>& list = first_scenes();
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Scene* s = scene(list[i].path, view_w, view_h, list[i].show);
        if (!tick(0.7f + 0.15f * float(i + 1) / float(list.size()))) return;
        if (!s || !list[i].art) continue;
        int hidden_from = -1;
        for (std::size_t k = 0; k < s->frames.size(); ++k) {
            const ui::SolvedFrame& f = s->frames[k];
            if (hidden_from >= 0 && f.depth > hidden_from) continue;
            hidden_from = -1;
            if (s->props[k].hidden || f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage") {
                hidden_from = f.depth;
                continue;
            }
            const std::string& ref = s->props[k].layer[0].texture;
            if (!ref.empty() && std::find(art.begin(), art.end(), ref) == art.end()) art.push_back(ref);
        }
    }
    for (std::size_t i = 0; i < art.size(); ++i) {
        image(art[i]);
        if (!tick(0.85f + 0.15f * float(i + 1) / float(art.size()))) return;
    }
}

void FrontEnd::prepare_menu(std::uint32_t view_w, std::uint32_t view_h, StartProgress& progress) {
    static const bool sound_old = std::getenv("OMC_MENU_SOUND_START_OLD") != nullptr;
    if (!sound_old) host_.menu_sound.open(cat_, store_);
    if (RetailGlue::switched_off()) return;
    try {
        if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
        retail_->prepare(view_w, view_h, [&progress](float part) {
            const int want = int(part * float(progress.total.load()));
            int had = progress.done.load();
            while (had < want && !progress.done.compare_exchange_weak(had, want)) {
            }
            return !progress.cancel.load();
        });
        if (!progress.cancel.load()) ensure_overlay_font();
    } catch (const std::exception&) {
    }
}

}

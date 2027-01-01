#include "omc/app/front_end.hpp"

#include <algorithm>
#include <functional>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/mercenary_window.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/research_window.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/store_window.hpp"
#include "omc/app/window_film.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/unit_films.hpp"

namespace omc::app {

namespace {

using campaign::StoryKind;
using campaign::StoryPanels;
using campaign::StoryText;

std::vector<std::string> pictures_of(const StoryPanels& model, const campaign::MissionScript::PlanetPanel& planets) {
    std::vector<std::string> out;
    const auto add = [&out](const std::string& ref) {
        if (!ref.empty() && std::find(out.begin(), out.end(), ref) == out.end()) out.push_back(ref);
    };
    add(planets.background);
    for (const campaign::MissionScript::Planet& p : planets.planets)
        if (const auto icon = p.text.find("TechnologyIconFilePath"); icon != p.text.end()) add(icon->second);
    const std::function<void(std::int32_t, int)> walk = [&](std::int32_t parent, int depth) {
        for (int k = 0; k < int(StoryKind::Count); ++k)
            for (const std::int32_t id : model.entries(StoryKind(k), parent)) {
                for (const StoryText field : {StoryText::Image, StoryText::ContactImage, StoryText::TechImage}) add(model.find(id)->text(field));
                if (depth < 4) walk(id, depth + 1);
            }
    };
    walk(0, 0);
    return out;
}

void foresee_films(MenuAhead& ahead, casc::Storage& store, const StoryPanels& model) {
    if (WindowFilm::ahead_old()) return;
    std::vector<std::string> films;
    const auto add = [&](std::int32_t item) {
        const campaign::StoryEntry* e = model.find(item);
        if (e && !e->text(StoryText::Film).empty()) films.push_back(e->text(StoryText::Film));
    };
    const StoreWindowShelf shelf = StoreWindow::shelf(model);
    std::int32_t ware = shelf.item;
    if (!ware && !shelf.tabs.empty() && !shelf.tabs[std::size_t(shelf.open)].groups.empty())
        if (const auto wares = model.visible_entries(0, StoryKind::Item, shelf.tabs[std::size_t(shelf.open)].groups.front()); !wares.empty()) ware = wares.front();
    add(ware);
    add(ResearchWindow::shelf(model).item);
    WindowFilm::keep_only(films);
    for (const std::string& film : films)
        if (!WindowFilm::kept(film))
            ahead.ask_next("film|" + film, [film, &store](RetailGlue&) -> MenuAhead::Adopt {
                auto got = std::make_shared<std::vector<std::uint8_t>>(read_film(store, video::film_path(film)));
                return [film, got] { WindowFilm::keep(film, std::move(*got)); };
            });
}

}

void FrontEnd::foresee_windows() {
    if (window_wait_old() || !campaign_.mission_match || !retail_ || !retail_->ready()) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    if (script.planet_panel_shown() || script.story_panel_shown() != campaign::StoryPanel::Count) return;
    const StoryPanels& model = script.story_panels();
    const std::size_t now = std::size_t(model.revision()) * 131 + script.planet_panel().planets.size() + 1;
    if (backdrop_.room_seen != now) {
        backdrop_.room_seen = now;
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        retail_->foresee(pictures_of(model, script.planet_panel()));
        backdrop_.room_models = StoreWindow::models(model);
        for (auto& link : MercenaryWindow::models(model)) backdrop_.room_models.push_back(std::move(link));
        std::reverse(backdrop_.room_models.begin(), backdrop_.room_models.end());
        foresee_films(*backdrop_.ahead, store_, model);
    }
    if (backdrop_.room_models.empty()) return;
    const std::size_t limit = MeleeModels::memory_limit();
    if (limit && models_.memory_bytes(nullptr) >= limit / 4 * 3) {
        backdrop_.room_models.clear();
        return;
    }
    const auto& [kind, link] = backdrop_.room_models.back();
    if (planet_picture_ready(link, kind)) backdrop_.room_models.pop_back();
}

}

#include <algorithm>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

std::vector<std::string> MissionScript::awaited_markers(bool all) const {
    std::vector<std::string> out;
    for (const script::EventReg& r : rt_.registrations()) {
        if (r.done || r.event != "MovieFunction" || r.args.size() < 3) continue;
        const bool awaited = all || std::any_of(hub_.trigger_waits.begin(), hub_.trigger_waits.end(), [&](const TriggerWait& w) { return w.trigger == r.trigger; });
        if (awaited && std::find(out.begin(), out.end(), r.args[2].str()) == out.end()) out.push_back(r.args[2].str());
    }
    return out;
}

bool MissionScript::raise_film_over(int script_player, std::int32_t unit, std::int32_t mark, const std::string& name) {
    const auto film = std::find_if(room_.films.begin(), room_.films.end(), [&](const UnitFilm& f) { return f.unit == unit; });
    if (mark > 0) {
        if (film == room_.films.end() || !marks_.scene.told.insert({film->start_tick, mark, name}).second) return false;
        raise_movie_marker(script_player, name);
        return true;
    }
    std::vector<std::string> names = awaited_markers();
    if (film != room_.films.end())
        for (const auto& [start, index, said] : marks_.scene.told)
            if (start == film->start_tick) names.erase(std::remove(names.begin(), names.end(), said), names.end());
    for (const std::string& name : names) raise_movie_marker(script_player, name);
    return !names.empty();
}

}

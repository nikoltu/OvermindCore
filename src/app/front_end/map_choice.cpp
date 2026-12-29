#include "omc/app/front_end.hpp"

#include "front_end_internal.hpp"

namespace omc::app {

void FrontEnd::set_maps(std::vector<platform::MapEntry> maps) {
    setup_.set_list(std::move(maps), arena_ ? kArenaLabel : kNoArenaLabel, shell_v1() ? std::string() : settings_.lobby_map());
}

bool FrontEnd::set_lobby_format(LobbyFormat f) {
    const int starts = map_start_count(setup_.sel_map);
    if (lobby_format_players(f, starts) > starts) return false;
    lobby_.lobby_format = f;
    lobby_.lobby_slots = lobby_preset(f, starts, settings_.profile_race(), settings_.opponent_race(), settings_.ai_difficulty());
    load_.match_error.clear();
    return true;
}

}

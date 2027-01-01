#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/melee_game.hpp"
#include "omc/session/race.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/render/input.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

class NetPlay;
struct NetStart;

enum class LobbyFormat { OneVsOne, TwoVsTwo, ThreeVsThree, FourVsFour, FreeForAll };

struct LobbySlot {
    LobbyRace pick = LobbyRace::Terran;
    MeleeSlot::Controller controller = MeleeSlot::Controller::AI;
    int difficulty = 0;
    int team = -1;
    bool open = false;
};

struct NetLobby {
    static std::vector<MeleeSlot> two_player_slots(Race r0, Race r1);
    static int format_players(LobbyFormat f, int starts);
    static std::vector<LobbySlot> preset(LobbyFormat f, int rows, LobbyRace you, LobbyRace ai, int tier);
    static std::vector<LobbySlot> custom_preset(int starts, LobbyRace you, LobbyRace ai, int tier);
    static std::vector<MeleeSlot> start_seats(const NetStart& s);

    void set_races(Race r0, Race r1);
    void seat_from_log(const OrderLog& log);
    std::string seat_rows(bool custom, std::uint64_t seed);
    std::vector<int> picked_colours(bool custom) const;
    int own_seat() const;
    std::string seat_name(int seat, const std::string& profile_name) const;
    std::vector<LobbySlot>& edit_slots(ScreenId top) { return top == ScreenId::Custom ? custom_slots : lobby_slots; }

    std::string blocked() const;
    bool browse(bool on);
    void enter_net_match(int seat);
    void seat_config(MeleeGameConfig& cfg, bool replay, bool mission);
    void attach(MeleeGame& game, const data::Catalog& cat);
    void finish(MeleeGame* game);
    void pump();
    void pump_while_loading(std::size_t done, std::size_t steps);
    bool window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in, std::vector<std::uint8_t>* out, float dt_ms,
                shell::Rect* covered, const shell::Faces& faces, ShellFx& fx);

    NetPlay* net = nullptr;
    bool net_match = false;
    int net_seat = -1;
    bool net_browsing = false;
    ScreenId net_setup_was = ScreenId::Lobby;
    shell::UiState net_ui;
    std::vector<MeleeSlot> slots = two_player_slots(Race::Terran, Race::Terran);
    LobbyRace p0_pick = LobbyRace::Terran, p1_pick = LobbyRace::Terran;
    std::vector<LobbySlot> lobby_slots;
    LobbyFormat lobby_format = LobbyFormat::OneVsOne;
    std::vector<int> seat_colour = std::vector<int>(16, -1);
    bool lobby_coloured = false;
    bool start_countdown = false;
    float countdown_ms = 0.0f;
    std::vector<LobbySlot> custom_slots;
    int custom_map = -1;
    ScreenId setup_screen = ScreenId::Lobby;
    bool custom_lobby_open = false;
};

}

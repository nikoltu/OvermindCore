#include "omc/app/front_end/net_lobby.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "omc/app/net_play.hpp"
#include "omc/app/race_melee_setup.hpp"
#include "omc/data/catalog_hash.hpp"

namespace omc::app {

namespace v2 = theme::v2;

std::vector<MeleeSlot> NetLobby::two_player_slots(Race r0, Race r1) {
    std::vector<MeleeSlot> s(2);
    s[0].race = r0;
    s[0].controller = MeleeSlot::Controller::Human;
    s[1].race = r1;
    return s;
}

void NetLobby::set_races(Race r0, Race r1) {
    slots = two_player_slots(r0, r1);
    net_seat = -1;
}

int NetLobby::format_players(LobbyFormat f, int starts) {
    switch (f) {
        case LobbyFormat::OneVsOne: return 2;
        case LobbyFormat::TwoVsTwo: return 4;
        case LobbyFormat::ThreeVsThree: return 6;
        case LobbyFormat::FourVsFour: return 8;
        case LobbyFormat::FreeForAll: return std::max(2, std::min(8, starts));
    }
    return 2;
}

std::vector<LobbySlot> NetLobby::preset(LobbyFormat f, int rows, LobbyRace you, LobbyRace ai, int tier) {
    const int players = format_players(f, rows);
    std::vector<LobbySlot> out(std::size_t(std::max(rows, players)));
    for (int i = 0; i < int(out.size()); ++i) {
        LobbySlot& s = out[std::size_t(i)];
        if (i >= players) {
            s.controller = MeleeSlot::Controller::Closed;
            s.pick = ai;
            continue;
        }
        s.controller = i == 0 ? MeleeSlot::Controller::Human : MeleeSlot::Controller::AI;
        s.pick = i == 0 ? you : ai;
        s.difficulty = i == 0 ? 0 : tier;
        s.team = (f == LobbyFormat::OneVsOne || f == LobbyFormat::FreeForAll) ? -1 : (i < players / 2 ? 0 : 1);
    }
    return out;
}

std::vector<LobbySlot> NetLobby::custom_preset(int starts, LobbyRace you, LobbyRace ai, int tier) {
    std::vector<LobbySlot> out(std::size_t(std::max(2, std::min(8, starts))));
    for (std::size_t i = 0; i < out.size(); ++i) {
        LobbySlot& s = out[i];
        s.pick = i == 0 ? you : ai;
        s.team = -1;
        if (i < 2) {
            s.controller = i == 0 ? MeleeSlot::Controller::Human : MeleeSlot::Controller::AI;
            s.difficulty = i == 0 ? 0 : tier;
        } else {
            s.controller = MeleeSlot::Controller::Closed;
            s.open = true;
        }
    }
    return out;
}

void NetLobby::seat_from_log(const OrderLog& log) {
    if (log.player_races.size() < 2) return;
    slots.clear();
    net_seat = log.recorder_seat;
    for (std::size_t p = 0; p < log.player_races.size(); ++p) {
        MeleeSlot sl;
        sl.race = Race(std::max(0, std::min(2, int(log.player_races[p]))));
        sl.team = log.team_of(p);
        sl.colour = log.colour_of(p);
        sl.controller = log.controller_of(p) == 0 ? MeleeSlot::Controller::Human : MeleeSlot::Controller::AI;
        if (p < log.player_names.size()) sl.name = log.player_names[p];
        slots.push_back(sl);
    }
}

std::string NetLobby::seat_rows(bool custom, std::uint64_t seed) {
    const std::vector<LobbySlot>& rows = custom ? custom_slots : lobby_slots;
    if ((!custom && lobby_format == LobbyFormat::OneVsOne) || rows.empty()) {
        set_races(resolve_lobby_race(p0_pick, seed, 0), resolve_lobby_race(p1_pick, seed, 1));
    } else {
        std::vector<MeleeSlot> s;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const LobbySlot& row = rows[i];
            if (row.controller == MeleeSlot::Controller::Closed) continue;
            MeleeSlot sl;
            sl.race = resolve_lobby_race(row.pick, seed, int(i));
            sl.controller = row.controller;
            sl.difficulty = row.controller == MeleeSlot::Controller::AI ? row.difficulty : 0;
            sl.team = row.team;
            s.push_back(sl);
        }
        bool shared = false, one_side = !s.empty();
        for (std::size_t a = 0; a < s.size(); ++a)
            for (std::size_t b = a + 1; b < s.size(); ++b) {
                if (s[a].team >= 0 && s[a].team == s[b].team) shared = true;
                if (s[a].team < 0 || s[a].team != s[b].team) one_side = false;
            }
        if (!shared)
            for (MeleeSlot& sl : s) sl.team = -1;
        if (s.size() < 2) return "a melee needs two players or more - open a row";
        if (shared && one_side) return "every player is on one team - nobody to fight";
        slots = std::move(s);
        net_seat = -1;
    }
    return std::string();
}

std::vector<int> NetLobby::picked_colours(bool custom) const {
    const std::vector<LobbySlot>& rows = custom ? custom_slots : lobby_slots;
    const bool pair = !custom && lobby_format == LobbyFormat::OneVsOne;
    std::vector<int> picked;
    if (pair || rows.empty()) picked = {seat_colour[0], seat_colour[1]};
    else
        for (std::size_t i = 0; i < rows.size() && i < seat_colour.size(); ++i)
            if (rows[i].controller != MeleeSlot::Controller::Closed) picked.push_back(seat_colour[i]);
    bool chosen = false;
    for (int c : picked) chosen = chosen || c >= 0;
    if (!chosen || picked.size() != slots.size()) picked.clear();
    return picked;
}

int NetLobby::own_seat() const {
    static const bool old = std::getenv("OMC_OWN_SEAT_OLD") != nullptr;
    if (old) return 0;
    if (net_seat >= 0 && std::size_t(net_seat) < slots.size()) return net_seat;
    return std::max(0, melee_human_player(slots));
}

std::string NetLobby::seat_name(int seat, const std::string& profile_name) const {
    static const bool old = std::getenv("OMC_SEAT_NAMES_OLD") != nullptr;
    if (old) return seat == own_seat() ? profile_name : std::string("A.I.");
    if (seat < 0 || std::size_t(seat) >= slots.size() || slots[std::size_t(seat)].controller != MeleeSlot::Controller::Human) return "A.I.";
    const std::string& name = slots[std::size_t(seat)].name;
    if (!name.empty()) return name;
    return seat == own_seat() ? profile_name : "Player " + std::to_string(seat + 1);
}

std::string NetLobby::blocked() const {
    if (!net) return "Network play is not part of this build.";
    if (Match::command_bus_old() || Match::action_bus_old() || std::getenv("OMC_NET_PRICE_OLD"))
        return "An old command switch is set, so network play is off.";
    return std::string();
}

bool NetLobby::browse(bool on) {
    if (!net || net_browsing == on) return true;
    net_browsing = on;
    return net->browse(on) || !on;
}

std::vector<MeleeSlot> NetLobby::start_seats(const NetStart& s) {
    std::vector<MeleeSlot> slots;
    bool shared = false;
    for (std::size_t i = 0; i < s.players.size(); ++i) {
        const NetPlayer& p = s.players[i];
        MeleeSlot sl;
        sl.race = resolve_lobby_race(p.race, s.seed, int(i));
        sl.controller = p.human ? MeleeSlot::Controller::Human : MeleeSlot::Controller::AI;
        sl.difficulty = p.human ? 0 : std::max(1, p.difficulty);
        sl.team = p.team;
        sl.colour = p.colour;
        if (p.human) sl.name = p.name;
        for (const MeleeSlot& o : slots) shared = shared || (o.team >= 0 && o.team == sl.team);
        slots.push_back(sl);
    }
    if (!shared)
        for (MeleeSlot& sl : slots) sl.team = -1;
    return slots;
}

void NetLobby::enter_net_match(int seat) {
    net_setup_was = setup_screen;
    setup_screen = ScreenId::Lan;
    net_match = true;
    net_seat = seat;
}

void NetLobby::seat_config(MeleeGameConfig& cfg, bool replay, bool mission) {
    if (!net_match && !replay) {
        net_seat = -1;
        std::array<int, 16> picked;
        if (!lobby_coloured || mission)
            for (MeleeSlot& sl : slots) sl.colour = -1;
        else if (seat_team_slots(slots, picked))
            set_map_team_slots(picked);
        return;
    }
    std::vector<int> humans;
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (slots[i].controller == MeleeSlot::Controller::Human) humans.push_back(int(i));
    if (net_match || humans.size() > 1) cfg.human_slots = std::move(humans);
    if (replay && net_seat >= 0) cfg.human_player = own_seat();
    std::array<int, 16> colours;
    if (seat_team_slots(slots, colours)) set_map_team_slots(colours);
    if (!net_match) return;
    cfg.human_player = net_seat;
    cfg.ai_difficulty = MeleeGameConfig{}.ai_difficulty;
}

void NetLobby::attach(MeleeGame& game, const data::Catalog& cat) {
    game.set_pause_actions(nullptr, nullptr);
    game.set_reveal_map(false);
    game.attach_net(net);
    net_ui = shell::UiState{};
    net->loaded(data::sim_data_hash(cat));
}

void NetLobby::pump() {
    net->pump(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void NetLobby::pump_while_loading(std::size_t done, std::size_t steps) {
    if (!net_match || !net) return;
    pump();
    if (net->stage() == NetStage::Loading && steps) net->set_progress(int(done * 100 / steps));
}

void NetLobby::finish(MeleeGame* game) {
    if (!net_match) return;
    net_match = false;
    setup_screen = net_setup_was;
    if (game) game->attach_net(nullptr);
    if (net->stage() != NetStage::Ended) net->leave();
}

bool NetLobby::window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                      std::vector<std::uint8_t>* out, float dt_ms, shell::Rect* covered, const shell::Faces& faces, ShellFx& fx) {
    const NetStatus st = net->status();
    const std::vector<NetPlayer>& players = net->start().players;
    std::string title, body, tally;
    const NetVoteRow* vote = nullptr;
    bool drop = false, leave = false, resume = false;
    if (net->stage() == NetStage::Ended || st.lost) {
        title = st.lost ? "CONNECTION LOST" : "MATCH NOT STARTED";
        body = net->message();
        if (net->return_offer().available) body += ". You can return from the LAN game screen.";
        leave = true;
    } else if (st.desync) {
        title = "MATCH OUT OF STEP";
        body = "The players' games no longer agree. The match is paused.";
        leave = true;
    } else if (st.returning) {
        title = "RETURNING TO THE MATCH";
        body = "Catching up with the other players: " + std::to_string(st.return_percent) + "%";
        leave = true;
    } else if (!st.running) {
        title = "WAITING FOR PLAYERS";
        body = "The match starts when everyone has loaded.";
        leave = true;
    } else if (!st.lag.empty()) {
        title = "WAITING FOR A PLAYER";
        for (const NetLagRow& r : st.lag) {
            if (r.player < 0 || std::size_t(r.player) >= players.size()) continue;
            if (!body.empty()) body += ", ";
            body += players[std::size_t(r.player)].name + " (" + std::to_string(int(r.ms / 1000.0)) + " s" +
                    (r.returning ? ", returning" : r.away ? ", seat held for " + std::to_string(int(r.hold_ms / 1000.0)) + " s" : "") + ")";
        }
        for (const NetVoteRow& v : st.votes) {
            if (!v.open || v.player < 0 || std::size_t(v.player) >= players.size()) continue;
            const bool undecided = v.can_vote && !v.voted_drop && !v.voted_wait;
            const bool chosen = vote && vote->can_vote && !vote->voted_drop && !vote->voted_wait;
            if (!vote || (undecided && !chosen)) vote = &v;
        }
        if (vote)
            tally = "Drop " + players[std::size_t(vote->player)].name + ": " + std::to_string(vote->in_favour) + " of " +
                    std::to_string(vote->needed) + " votes needed";
        drop = st.can_drop && !vote;
    } else if (st.paused && st.pause_player >= 0 && std::size_t(st.pause_player) < players.size()) {
        title = "PAUSED BY " + players[std::size_t(st.pause_player)].name;
        body = "Pause " + std::to_string(st.pauses_used) + " of " + std::to_string(st.pauses_max);
        if (!st.can_resume) body += ". You may resume in " + std::to_string(int(st.resume_wait_ms / 1000.0) + 1) + " s";
        resume = st.can_resume;
    } else {
        return false;
    }
    shell::Ui ui(pass, view_w, view_h, in, out, fx, net_ui, faces, dt_ms);
    const bool voting = vote && vote->can_vote;
    const bool buttons = drop || leave || resume || voting;
    const shell::Rect box = ui.at(716.0f, 220.0f, 700.0f, buttons ? 220.0f : tally.empty() ? 130.0f : 150.0f);
    if (covered) *covered = box;
    ui.fill(box, v2::kSurface1);
    ui.edge(box, v2::kLine3);
    ui.text(ui.at(740.0f, 236.0f, 652.0f, 40.0f), title, v2::kH3, v2::kTextHi, shell::Align::Centre);
    ui.text(ui.at(740.0f, 286.0f, 652.0f, 36.0f), body, v2::kSmall, v2::kTextBody, shell::Align::Centre);
    if (!tally.empty()) ui.text(ui.at(740.0f, 316.0f, 652.0f, 30.0f), tally, v2::kSmall, v2::kTextBody, shell::Align::Centre);
    if (voting) {
        shell::Opts yes, no;
        yes.enabled = !vote->voted_drop;
        no.enabled = !vote->voted_wait;
        if (ui.button("net/vote_drop", ui.at(740.0f, 352.0f, 316.0f, 64.0f), "Drop player", shell::ButtonKind::Normal, yes))
            net->vote_drop(vote->player, true);
        if (ui.button("net/vote_wait", ui.at(1076.0f, 352.0f, 316.0f, 64.0f), "Keep waiting", shell::ButtonKind::Normal, no))
            net->vote_drop(vote->player, false);
    }
    if (drop && ui.button("net/drop", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Drop player")) net->drop_lagging();
    if (resume && ui.button("net/resume", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Resume")) net->request_pause(false);
    return leave && ui.button("net/leave", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Leave match");
}

}

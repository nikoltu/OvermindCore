#include <algorithm>
#include <cstdlib>

#include "omc/app/front_end.hpp"
#include "omc/app/net_play.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

constexpr layout::R kNotice{64, 128, 2005, 72};
constexpr layout::R kReturn{1757, 134, 300, 60};
constexpr layout::R kForget{1537, 134, 204, 60};
constexpr layout::R kGames{64, 232, 1349, 880};
constexpr float kColGame = 88.0f, kColMap = 560.0f, kColPlayers = 1100.0f, kHeadY = 296.0f;
constexpr layout::R kGameRows{88, 340, 1301, 560};
constexpr layout::R kEmptyTitle{64, 560, 1349, 40};
constexpr layout::R kEmptyLine{64, 612, 1349, 32};
constexpr layout::R kAddressLabel{88, 916, 600, 24};
constexpr layout::R kAddress{88, 944, 620, 56};
constexpr layout::R kJoin{724, 940, 300, 64};
constexpr layout::R kRefresh{88, 1024, 300, 64};
constexpr layout::R kJoinGame{1089, 1024, 300, 64};
constexpr layout::R kHost{1445, 232, 624, 880};
constexpr layout::R kMaps{1469, 344, 576, 616};
constexpr layout::R kHostGame{1469, 992, 576, 96};

constexpr layout::R kSlots{64, 232, 1349, 880};
constexpr float kColPlayer = 88.0f, kColRace = 520.0f, kColTeam = 760.0f, kColState = 960.0f, kColAct = 1210.0f, kSlotTop = 340.0f, kSlotPitch = 84.0f, kSlotH = 64.0f;
constexpr layout::R kChat{1445, 232, 624, 640};
constexpr float kChatTop = 304.0f, kChatPitch = 32.0f;
constexpr int kChatRows = 15;

std::string shown_map(ShellCtx& ctx, const std::string& file) {
    static const bool old = std::getenv("OMC_LAN_MAP_FILE_OLD") != nullptr;
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    for (std::size_t i = 0; !old && !file.empty() && i < maps.size(); ++i) {
        const std::string& p = maps[i].path;
        if (p.substr(p.find_last_of("/\\") + 1) == file) return ctx.map_title(int(i));
    }
    return file;
}
constexpr layout::R kSay{1469, 800, 576, 56};
constexpr layout::R kGo{1445, 896, 624, 96};
constexpr layout::R kLeave{1445, 1016, 624, 72};

const LobbyRace kRaceCells[4] = {LobbyRace::Terran, LobbyRace::Zerg, LobbyRace::Protoss, LobbyRace::Random};

int race_cell(LobbyRace r) {
    for (int i = 0; i < 4; ++i)
        if (kRaceCells[i] == r) return i;
    return 3;
}

bool parse_address(std::string text, std::string& host, std::uint16_t& port) {
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    port = 0;
    const std::size_t colon = text.find(':');
    host = text.substr(0, colon);
    if (host.empty()) return false;
    if (colon == std::string::npos) return true;
    const std::string digits = text.substr(colon + 1);
    if (digits.empty() || digits.size() > 5 || digits.find_first_not_of("0123456789") != std::string::npos) return false;
    const int n = std::atoi(digits.c_str());
    port = std::uint16_t(n);
    return n > 0 && n < 65536;
}

std::string ready_word(const NetSlotRow& s, bool host_seat) {
    if (s.kind == NetSlotKind::Computer) return "Ready";
    if (s.kind != NetSlotKind::Human) return std::string();
    if (s.map == NetMapState::Missing) return "Map missing";
    if (s.map == NetMapState::Different) return "Other map file";
    if (host_seat) return "Host";
    if (s.map == NetMapState::Unknown) return "Checking map";
    return s.ready ? "Ready" : "Not ready";
}

void browser(Ui& ui, ShellCtx& ctx, NetPlay& net) {
    FrontEnd& fe = ctx.fe;
    UiState& st = ui.state();
    const bool joining = net.stage() == NetStage::Joining;
    if (ui.input() && !joining) fe.net_browse(true);
    if (ui.input()) st.num.erase("lan/seated");

    const std::string blocked = fe.net_blocked();
    std::string head = "Games on this network", line = "Pick a game to join, join by address, or host your own.";
    State tone = State::Ok;
    if (!blocked.empty()) {
        head = "Not available";
        line = blocked;
        tone = State::Warn;
    } else if (joining) {
        head = "Joining";
        line = "Waiting for the host to answer. Esc stops.";
    } else if (!net.message().empty()) {
        head = "Not connected";
        line = net.message();
        tone = State::Err;
    }
    const NetReturnOffer offer = net.return_offer();
    const bool offered = offer.available && blocked.empty() && !joining;
    if (offered && net.message().empty()) {
        head = "Match still running";
        line = "You can return to your seat on " + shown_map(ctx, offer.map_name) + " at " + offer.address + ".";
        tone = State::Warn;
    }
    ui.banner(ui.at(kNotice), tone, head, line);
    ui.publish_region("lan/notice", ui.at(kNotice), line);

    if (offered) {
        Opts o;
        o.hint = "Connect to the host again and catch up with the match.";
        if (ui.button("lan/return", ui.at(kReturn), "Return to match", ButtonKind::Primary, o)) {
            fe.net_browse(false);
            net.return_to_match();
            return;
        }
        if (ui.button("lan/forget", ui.at(kForget), "Forget it", ButtonKind::Normal)) net.forget_match();
    }

    ui.panel(ui.at(kGames), "Games on this network");
    ui.text(ui.at(kColGame, kHeadY, kColMap - kColGame - 16.0f, 24.0f), "GAME", v2::kLabel, v2::kTextMuted);
    ui.text(ui.at(kColMap, kHeadY, kColPlayers - kColMap - 16.0f, 24.0f), "MAP", v2::kLabel, v2::kTextMuted);
    ui.text(ui.at(kColPlayers, kHeadY, 280.0f, 24.0f), "PLAYERS", v2::kLabel, v2::kTextMuted);
    ui.fill(ui.at(kColGame, kHeadY + 32.0f, 1301.0f, 2.0f), v2::kLine1);

    const std::vector<NetGameRow> games = net.games();
    std::string& picked = st.str["lan/picked"];
    int sel = -1;
    for (std::size_t i = 0; i < games.size(); ++i)
        if (games[i].address + ":" + std::to_string(games[i].port) + "/" + games[i].host_name == picked) sel = int(i);
    bool enter_game = false;
    if (games.empty()) {
        ui.text(ui.at(kEmptyTitle), "No games found yet", v2::kH3, v2::kTextHi, Align::Centre);
        ui.text(ui.at(kEmptyLine), "Games hosted on this network appear here by themselves.", v2::kBody, v2::kTextBody, Align::Centre);
    } else {
        const Rect vp = ui.at(kGameRows);
        const Ui::Range rg = ui.list("lan/games", vp, int(games.size()), ui.px(68.0f), ui.px(64.0f), 1, sel);
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const NetGameRow& g = games[std::size_t(i)];
            const Rect r = ui.list_item_rect(i);
            Opts o;
            o.hint = g.same_build ? g.address + ":" + std::to_string(g.port) : "This game runs another version of the client or its data.";
            if (ui.item("lan/game" + std::to_string(i), r, i == sel, std::string(), o)) {
                sel = i;
                enter_game = enter_game || ui.double_clicked();
            }
            const int pad = ui.px(16.0f);
            const auto cell = [&](float x, float w) { const Rect c = ui.at(x, 0.0f, w, 1.0f); return Rect{std::max(c.x0, r.x0 + pad), r.y0, std::min(c.x1, r.x1 - pad), r.y1}; };
            ui.text(cell(kColGame + 16.0f, kColMap - kColGame - 32.0f), g.host_name, v2::kBody, g.same_build ? v2::kTextHi : v2::kTextFaint);
            ui.text(cell(kColMap, kColPlayers - kColMap - 16.0f), shown_map(ctx, g.map_name), v2::kBody, g.same_build ? v2::kTextBody : v2::kTextFaint);
            ui.text(cell(kColPlayers, 280.0f), std::to_string(g.used) + " / " + std::to_string(g.total) + (g.same_build ? "" : "  Other version"), v2::kBody,
                    g.same_build ? v2::kTextBody : v2::kWarn);
        }
        ui.list_end();
        if (sel >= 0 && sel < int(games.size())) {
            const NetGameRow& g = games[std::size_t(sel)];
            picked = g.address + ":" + std::to_string(g.port) + "/" + g.host_name;
        }
    }
    const bool can = blocked.empty() && !joining;
    const bool have = sel >= 0 && sel < int(games.size());
    {
        Opts o;
        o.enabled = can;
        o.why_disabled = blocked;
        o.hint = "Clear the list and search again.";
        if (ui.button("lan/refresh", ui.at(kRefresh), "Refresh", ButtonKind::Normal, o)) fe.net_refresh();
    }
    {
        Opts o;
        o.enabled = can && have && games[std::size_t(sel)].same_build;
        o.why_disabled = !have ? "Pick a game first." : "This game runs another version of the client or its data.";
        const bool go = ui.button("lan/join_game", ui.at(kJoinGame), "Join game", ButtonKind::Primary, o);
        if (o.enabled && (go || enter_game)) {
            fe.net_join(games[std::size_t(sel)].address, games[std::size_t(sel)].port);
            return;
        }
    }
    ui.text(ui.at(kAddressLabel), "JOIN BY ADDRESS", v2::kLabel, v2::kTextMuted);
    std::string& address = st.str["lan/address"];
    {
        Opts o;
        o.enabled = can;
        o.hint = "The host's address on this network, with :port when it is not the usual one.";
        ui.text_field("lan/address", ui.at(kAddress), address, 21, "192.168.0.10", o);
        std::string host_name;
        std::uint16_t port = 0;
        Opts j;
        j.enabled = can && parse_address(address, host_name, port);
        j.why_disabled = "Type the host's address first.";
        if (ui.button("lan/join", ui.at(kJoin), "Join by address", ButtonKind::Normal, j)) {
            fe.net_join(host_name, port);
            return;
        }
    }

    const Rect host = ui.at(kHost);
    ui.panel(host, "Host a game");
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    std::vector<int> usable;
    for (int i = 0; i < int(maps.size()); ++i)
        if (fe.net_map_usable(i)) usable.push_back(i);
    if (!st.num.count("lan/map")) st.num["lan/map"] = ctx.setup_map();
    int row = -1;
    for (std::size_t i = 0; i < usable.size(); ++i)
        if (usable[i] == st.num["lan/map"]) row = int(i);
    const int pad = ui.px(24.0f);
    ui.text(Rect{host.x0 + pad, host.y0 + ui.px(76.0f), host.x1 - pad, host.y0 + ui.px(100.0f)}, "MAP", v2::kLabel, v2::kTextMuted);
    if (usable.empty()) {
        ui.text(ui.at(kMaps), "No maps found", v2::kBody, v2::kTextBody, Align::Centre);
    } else {
        const Ui::Range rg = ui.list("lan/maps", ui.at(kMaps), int(usable.size()), ui.px(60.0f), ui.px(56.0f), 1, row);
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const Rect r = ui.list_item_rect(i);
            if (ui.item("lan/map" + std::to_string(i), r, i == row)) row = i;
            ui.text(Rect{r.x0 + ui.px(16.0f), r.y0, r.x1 - ui.px(16.0f), r.y1}, ctx.map_title(usable[std::size_t(i)]), v2::kBody, i == row ? v2::kTextHi : v2::kTextBody);
        }
        ui.list_end();
        if (row >= 0 && row < int(usable.size())) st.num["lan/map"] = usable[std::size_t(row)];
    }
    {
        Opts o;
        o.enabled = can && row >= 0;
        o.why_disabled = !blocked.empty() ? blocked : "Pick a map first.";
        o.hint = "Open a lobby other players on this network can join.";
        if (ui.button("lan/host", ui.at(kHostGame), "Host game", ButtonKind::Primary, o)) fe.net_host(st.num["lan/map"]);
    }
}

void lobby(Ui& ui, ShellCtx& ctx, NetPlay& net) {
    UiState& st = ui.state();
    const NetLobbyView v = net.lobby();
    const bool counting = v.countdown > 0;
    if (ui.input() && v.slot >= 0 && !st.num.count("lan/seated")) {
        st.num["lan/seated"] = 1;
        net.set_race(v.slot, ctx.settings.profile_race());
    }
    int seated = 0;
    bool all_ready = true;
    const NetSlotRow* me = nullptr;
    for (int i = 0; i < int(v.slots.size()); ++i) {
        const NetSlotRow& s = v.slots[std::size_t(i)];
        if (i == v.slot) me = &s;
        if (s.kind == NetSlotKind::Human || s.kind == NetSlotKind::Computer) ++seated;
        if (s.kind == NetSlotKind::Human && i != (v.host ? v.slot : 0)) all_ready = all_ready && s.ready && s.map == NetMapState::Ready;
    }
    const std::string line = counting ? "The match starts in " + std::to_string(v.countdown) : "Map: " + shown_map(ctx, v.map_name) + "    Speed: " + ShellSettings::speed_name(GameClock::Speed(std::max(0, std::min(4, v.speed)))) +
                                 (v.host ? "    Port: " + std::to_string(v.port) : std::string());
    ui.banner(ui.at(kNotice), counting ? State::Warn : State::Ok, counting ? "Get ready" : (v.host ? "Hosting" : "Joined"), line);
    ui.publish_region("lan/notice", ui.at(kNotice), line);

    ui.panel(ui.at(kSlots), "Players");
    ui.text(ui.at(kColPlayer, kHeadY, kColRace - kColPlayer - 16.0f, 24.0f), "PLAYER", v2::kLabel, v2::kTextMuted);
    ui.text(ui.at(kColRace, kHeadY, kColTeam - kColRace - 16.0f, 24.0f), "RACE", v2::kLabel, v2::kTextMuted);
    ui.text(ui.at(kColTeam, kHeadY, kColState - kColTeam - 16.0f, 24.0f), "TEAM", v2::kLabel, v2::kTextMuted);
    ui.text(ui.at(kColState, kHeadY, kColAct - kColState - 16.0f, 24.0f), "STATE", v2::kLabel, v2::kTextMuted);
    static const std::vector<std::string> kRaces = {"Terran", "Zerg", "Protoss", "Random"};
    static const std::vector<std::string> kTeams = {"-", "Team 1", "Team 2", "Team 3", "Team 4"};
    std::vector<std::string> seats = {"Open", "Closed"};
    for (int t = 1; t <= 7; ++t) seats.push_back(std::string("A.I. ") + ShellSettings::difficulty_name(t));
    int player = 0;
    for (int i = 0; i < int(v.slots.size()); ++i) {
        const NetSlotRow& s = v.slots[std::size_t(i)];
        const std::string id = "lan/slot" + std::to_string(i);
        const float y = kSlotTop + kSlotPitch * float(i);
        const bool human = s.kind == NetSlotKind::Human, ai = s.kind == NetSlotKind::Computer;
        const bool mine = i == v.slot, edit = !counting && (mine || (v.host && ai));
        theme::Rgb tc{};
        if ((human || ai) && ctx.team_color(s.colour >= 0 ? s.colour : player, tc)) ui.fill(ui.at(kColPlayer - 16.0f, y + 8.0f, 8.0f, kSlotH - 16.0f), tc);
        if (human || ai) ++player;
        const Rect who = ui.at(kColPlayer, y, kColRace - kColPlayer - 16.0f, kSlotH);
        if (v.host && !human) {
            int pick = s.kind == NetSlotKind::Open ? 0 : s.kind == NetSlotKind::Closed ? 1 : std::max(1, std::min(7, s.difficulty)) + 1;
            Opts o;
            o.enabled = !counting;
            o.hint = "Open: a player can join. Closed: nobody plays here. A.I.: the computer plays here.";
            if (ui.dropdown(id + "/seat", who, seats, pick, o))
                net.set_slot(i, pick == 0 ? NetSlotKind::Open : pick == 1 ? NetSlotKind::Closed : NetSlotKind::Computer, pick >= 2 ? pick - 1 : 0);
        } else {
            const std::string name = human ? s.name + (mine ? " (you)" : "") : ai ? std::string("A.I. ") + ShellSettings::difficulty_name(std::max(1, s.difficulty))
                                     : s.kind == NetSlotKind::Open ? std::string("Open") : std::string("Closed");
            ui.text(who, name, v2::kBody, mine ? v2::kTextHi : human || ai ? v2::kTextBody : v2::kTextFaint);
        }
        if (human || ai) {
            int race = race_cell(s.race), team = std::max(0, std::min(4, s.team + 1));
            Opts o;
            o.enabled = edit;
            if (ui.dropdown(id + "/race", ui.at(kColRace, y, kColTeam - kColRace - 16.0f, kSlotH), kRaces, race, o)) net.set_race(i, kRaceCells[std::max(0, std::min(3, race))]);
            o.hint = "Players on one team are allies and win together. '-' plays alone.";
            if (ui.dropdown(id + "/team", ui.at(kColTeam, y, kColState - kColTeam - 16.0f, kSlotH), kTeams, team, o)) net.set_team(i, team - 1);
            const std::string word = ready_word(s, (v.host && mine) || (!v.host && i == 0 && human && !mine));
            const bool good = word == "Ready" || word == "Host";
            ui.text(ui.at(kColState, y, kColAct - kColState - 16.0f, kSlotH), word, v2::kBody, good ? v2::kOk : v2::kWarn);
        }
        const Rect act = ui.at(kColAct, y, 180.0f, kSlotH);
        if (v.host && human && !mine) {
            Opts o;
            o.danger = true;
            o.hint = "Remove this player from the lobby.";
            if (ui.button(id + "/kick", act, "Remove", ButtonKind::Normal, o)) net.kick(i);
        } else if (s.kind == NetSlotKind::Open && !counting) {
            if (ui.button(id + "/take", act, "Sit here", ButtonKind::Normal)) net.set_slot(i, NetSlotKind::Human, 0);
        }
    }

    ui.panel(ui.at(kChat), "Chat");
    const std::vector<std::string>& chat = net.chat_lines();
    const std::size_t from = chat.size() > std::size_t(kChatRows) ? chat.size() - std::size_t(kChatRows) : 0;
    for (std::size_t i = from; i < chat.size(); ++i)
        ui.text(ui.at(1469.0f, kChatTop + kChatPitch * float(i - from), 576.0f, kChatPitch), chat[i], v2::kSmall, v2::kTextBody);
    {
        std::string& say = st.str["lan/say"];
        const bool editing = st.edit_field == "lan/say";
        Opts o;
        o.hint = "Enter sends the line.";
        ui.text_field("lan/say", ui.at(kSay), say, 100, "Say something", o);
        if (ui.input() && editing && ui.keys().enter && !say.empty()) {
            net.say(say);
            say.clear();
            st.edit_field = "lan/say";
            st.caret = 0;
        }
    }

    Opts go;
    if (v.host) {
        go.enabled = counting || (seated >= 2 && all_ready);
        go.why_disabled = seated < 2 ? "The match needs two players or more." : "Not everyone is ready.";
        if (ui.button("lan/start", ui.at(kGo), counting ? "Stop the countdown" : "Start match", ButtonKind::Primary, go)) {
            if (counting) net.cancel_start();
            else net.start_match();
        }
        if (!go.enabled) ui.text(ui.at(1445.0f, 990.0f, 624.0f, 24.0f), go.why_disabled, v2::kSmall, v2::kWarn, Align::Centre);
    } else {
        const bool ready = me && me->ready;
        go.enabled = me && !counting && me->map == NetMapState::Ready;
        go.why_disabled = counting ? "The match is starting." : "This map file is not on this computer.";
        if (ui.button("lan/ready", ui.at(kGo), ready ? "Not ready" : "Ready", ButtonKind::Primary, go)) net.set_ready(!ready);
    }
    if (ui.button("lan/leave", ui.at(kLeave), "Leave lobby", ButtonKind::Normal)) net.close();

    if (ui.input()) {
        std::string sig = line + (all_ready ? "1" : "0") + std::to_string(v.slot);
        for (const NetSlotRow& s : v.slots)
            sig += "|" + s.name + "," + std::to_string(int(s.kind)) + std::to_string(int(s.race)) + std::to_string(s.team) + std::to_string(s.difficulty) + (s.ready ? "r" : "-") + std::to_string(int(s.map));
        for (std::size_t i = from; i < chat.size(); ++i) sig += "\n" + chat[i];
        st.str["lan/shown"] = std::move(sig);
    }
}

}

bool screen_lan(Ui& ui, ShellCtx& ctx) {
    NetPlay* net = ctx.fe.net();
    const NetStage stage = net ? net->stage() : NetStage::Idle;
    const bool inside = stage == NetStage::Lobby || stage == NetStage::Joining;
    chrome(ui, ctx, "LAN GAME", menu_chrome_flags(true), inside ? "ESC Leave" : "ESC Back");
    if (!net) {
        ui.banner(ui.at(kNotice), State::Warn, "Not available", ctx.fe.net_blocked());
        toasts(ui, ctx);
        return true;
    }
    if (inside && ui.escape_pending() && ui.state().open_dropdown.empty()) {
        ui.use_escape();
        net->close();
    } else if (stage == NetStage::Lobby) {
        lobby(ui, ctx, *net);
    } else {
        browser(ui, ctx, *net);
        if (ui.input()) {
            std::string sig = net->message() + std::to_string(int(net->stage()));
            const NetReturnOffer offer = net->return_offer();
            if (offer.available) sig += "|" + offer.map_name + offer.address;
            for (const NetGameRow& g : net->games())
                sig += "|" + g.host_name + g.address + std::to_string(g.port) + g.map_name + std::to_string(g.used) + "/" + std::to_string(g.total) + (g.same_build ? "" : "x");
            ui.state().str["lan/shown"] = std::move(sig);
        }
    }
    toasts(ui, ctx);
    return true;
}

}

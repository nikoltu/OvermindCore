#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "omc/app/front_end.hpp"
#include "omc/app/net_play.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace {

std::string base_name(const std::string& path) {
    const std::size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

}

void FrontEnd::set_net(NetPlay* net) {
    lobby_.net = net;
    if (lobby_.net)
        lobby_.net->set_map_lookup([this](const std::string& name, const core::Sha256Digest& sha) { return net_find_map(name, sha) >= 0; });
}

bool FrontEnd::net_map_usable(int index) const {
    return index >= 0 && index < int(setup_.maps.size()) && !setup_.maps[std::size_t(index)].path.empty() && !setup_.maps[std::size_t(index)].folder;
}

bool FrontEnd::net_map_digest(int index, core::Sha256Digest& out) const {
    const platform::MapEntry& e = setup_.maps[std::size_t(index)];
    std::vector<std::uint8_t> bytes;
    try {
        if (e.casc) {
            bytes = store_.read_by_name(e.path);
        } else {
            std::ifstream in(omc::platform::u8path(e.path), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
    } catch (const std::exception&) {
        return false;
    }
    if (bytes.empty()) return false;
    out = core::sha256(bytes.data(), bytes.size());
    return true;
}

int FrontEnd::net_find_map(const std::string& name, const core::Sha256Digest& sha) const {
    for (int i = 0; i < int(setup_.maps.size()); ++i) {
        core::Sha256Digest have{};
        if (net_map_usable(i) && base_name(setup_.maps[std::size_t(i)].path) == name && net_map_digest(i, have) && have == sha) return i;
    }
    return -1;
}

void FrontEnd::net_browse(bool on) {
    if (!lobby_.browse(on)) fx_.toast("The search for games could not be started", true);
}

void FrontEnd::net_refresh() {
    lobby_.net_browsing = false;
    net_browse(true);
}

bool FrontEnd::net_host(int map_index) {
    if (!net_blocked().empty() || !net_map_usable(map_index)) return false;
    NetHostSetup s;
    if (!net_map_digest(map_index, s.map_sha256)) {
        fx_.toast("The map file could not be read", true);
        return false;
    }
    s.map_name = base_name(setup_.maps[std::size_t(map_index)].path);
    s.slots = std::max(2, std::min(8, map_start_count(map_index)));
    s.speed = int(settings_.game_speed());
    settings_.set_lobby_map(setup_.maps[std::size_t(map_index)].path);
    lobby_.net->set_player_name(settings_.profile_name());
    net_browse(false);
    if (lobby_.net->host(s)) return true;
    fx_.toast(lobby_.net->message(), true);
    return false;
}

bool FrontEnd::net_join(const std::string& address, std::uint16_t port) {
    if (!net_blocked().empty()) return false;
    lobby_.net->set_player_name(settings_.profile_name());
    net_browse(false);
    if (lobby_.net->join(address, port)) return true;
    fx_.toast(lobby_.net->message(), true);
    return false;
}

void FrontEnd::net_frame() {
    if (!lobby_.net) return;
    lobby_.net->pump(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
    const NetStage stage = lobby_.net->stage();
    if (lobby_.net_match) {
        if (skirmish_) return;
        if (router_.top() != ScreenId::Loading) {
            const std::string why = load_.match_error;
            net_finish();
            if (!why.empty()) fx_.toast(why, true);
        } else if (stage == NetStage::Ended || stage == NetStage::Idle) {
            net_finish();
            leave_mission();
            load_.restart();
            router_.replace(ScreenId::Lan);
        } else if (!load_.load_plan.steps.empty()) {
            lobby_.net->set_progress(int(load_.load_plan.done * 100 / load_.load_plan.steps.size()));
        }
        return;
    }
    if (!router_.contains(ScreenId::Lan)) {
        net_browse(false);
        if (stage == NetStage::Joining || stage == NetStage::Lobby || stage == NetStage::Loading) lobby_.net->close();
        return;
    }
    if (stage == NetStage::Loading) net_begin_loading();
}

void FrontEnd::net_begin_loading() {
    const NetStart& s = lobby_.net->start();
    const int map = net_find_map(s.map_name, s.map_sha256);
    if (map < 0 || s.players.size() < 2) {
        lobby_.net->close();
        fx_.toast("The match could not be started", true);
        return;
    }
    leave_mission();
    drop_pending_replay();
    net_browse(false);
    lobby_.slots = NetLobby::start_seats(s);
    setup_.sel_map = map;
    load_.match_seed = s.seed;
    load_.match_error.clear();
    load_.restart();
    lobby_.enter_net_match(s.local_player);
    router_.unwind_to(ScreenId::Lan);
    router_.replace(ScreenId::Loading);
}

void FrontEnd::finish_match_setup() {
    static const bool achievements_old = std::getenv("OMC_MATCH_ACHIEVEMENTS_OLD") != nullptr || std::getenv("OMC_ACHIEVEMENTS_OLD") != nullptr;
    achievements_from_match_ = false;
    if (!achievements_old && !std::getenv("OMC_SHELL_V1") && (!recordings_.replay_pending || recordings_.resume_pending))
        skirmish_->set_pause_achievements_action([this] { achievements_from_match_ = true; });
    for (std::size_t p = 0; p < lobby_.slots.size(); ++p)
        if (lobby_.slots[p].controller == MeleeSlot::Controller::Human) skirmish_->set_player_name(int(p), seat_name(int(p)));
}

int shell::ShellCtx::own_seat() const { return fe.own_seat(); }
std::string shell::ShellCtx::seat_name(int seat) const { return fe.seat_name(seat); }
int shell::ShellCtx::rival_seat() const { return fe.rival_seat(); }

bool shell::ShellCtx::player_color(int player, theme::Rgb& out) {
    const std::vector<MeleeSlot>& seats = fe.lobby_.slots;
    const bool seated = player >= 0 && std::size_t(player) < seats.size() && seats[std::size_t(player)].colour >= 0;
    return team_color(seated ? seats[std::size_t(player)].colour : player, out);
}

void FrontEnd::net_attach() {
    if (lobby_.net_match) lobby_.attach(*skirmish_, cat_);
}

bool FrontEnd::net_window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                          std::vector<std::uint8_t>* out, float dt_ms, shell::Rect* covered) {
    if (!lobby_.net_match || !skirmish_ || router_.top() != ScreenId::InGame || !view_w || !view_h) return false;
    return lobby_.window(pass, view_w, view_h, in, out, dt_ms, covered, shell_faces(), fx_);
}

bool FrontEnd::net_window_input(render::InputState& in, float dt_ms) {
    if (!lobby_.net_match) return false;
    render::InputState mouse;
    mouse.view_w = in.view_w;
    mouse.view_h = in.view_h;
    mouse.mouse_x = in.mouse_x;
    mouse.mouse_y = in.mouse_y;
    mouse.left_down = in.left_down;
    shell::Rect box;
    const bool leave = net_window(shell::Pass::Input, in.view_w, in.view_h, &mouse, nullptr, dt_ms, &box);
    if (box.hit(in.mouse_x, in.mouse_y)) in.left_down = in.left_pressed = in.right_down = in.right_pressed = false;
    return leave;
}

void FrontEnd::net_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (lobby_.net_match && out.size() == std::size_t(view_w) * view_h * 4)
        net_window(shell::Pass::Paint, view_w, view_h, nullptr, &out, 0.0f, nullptr);
}

}

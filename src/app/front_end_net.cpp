#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "omc/app/front_end.hpp"
#include "omc/app/match.hpp"
#include "omc/app/net_play.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog_hash.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace v2 = theme::v2;

namespace {

std::string base_name(const std::string& path) {
    const std::size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

}

void FrontEnd::set_net(NetPlay* net) {
    net_ = net;
    if (net_)
        net_->set_map_lookup([this](const std::string& name, const core::Sha256Digest& sha) { return net_find_map(name, sha) >= 0; });
}

std::string FrontEnd::net_blocked() const {
    if (!net_) return "Network play is not part of this build.";
    if (Match::command_bus_old() || Match::action_bus_old() || std::getenv("OMC_NET_PRICE_OLD"))
        return "An old command switch is set, so network play is off.";
    return std::string();
}

bool FrontEnd::net_map_usable(int index) const {
    return index >= 0 && index < int(maps_.size()) && !maps_[std::size_t(index)].path.empty() && !maps_[std::size_t(index)].folder;
}

bool FrontEnd::net_map_digest(int index, core::Sha256Digest& out) const {
    const platform::MapEntry& e = maps_[std::size_t(index)];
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
    for (int i = 0; i < int(maps_.size()); ++i) {
        core::Sha256Digest have{};
        if (net_map_usable(i) && base_name(maps_[std::size_t(i)].path) == name && net_map_digest(i, have) && have == sha) return i;
    }
    return -1;
}

void FrontEnd::net_browse(bool on) {
    if (!net_ || net_browsing_ == on) return;
    net_browsing_ = on;
    if (!net_->browse(on) && on) fx_.toast("The search for games could not be started", true);
}

void FrontEnd::net_refresh() {
    net_browsing_ = false;
    net_browse(true);
}

bool FrontEnd::net_host(int map_index) {
    if (!net_blocked().empty() || !net_map_usable(map_index)) return false;
    NetHostSetup s;
    if (!net_map_digest(map_index, s.map_sha256)) {
        fx_.toast("The map file could not be read", true);
        return false;
    }
    s.map_name = base_name(maps_[std::size_t(map_index)].path);
    s.slots = std::max(2, std::min(8, map_start_count(map_index)));
    s.speed = int(settings_.game_speed());
    settings_.set_lobby_map(maps_[std::size_t(map_index)].path);
    net_->set_player_name(settings_.profile_name());
    net_browse(false);
    if (net_->host(s)) return true;
    fx_.toast(net_->message(), true);
    return false;
}

bool FrontEnd::net_join(const std::string& address, std::uint16_t port) {
    if (!net_blocked().empty()) return false;
    net_->set_player_name(settings_.profile_name());
    net_browse(false);
    if (net_->join(address, port)) return true;
    fx_.toast(net_->message(), true);
    return false;
}

void FrontEnd::net_frame() {
    if (!net_) return;
    net_->pump(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
    const NetStage stage = net_->stage();
    if (net_match_) {
        if (skirmish_) return;
        if (router_.top() != ScreenId::Loading) {
            const std::string why = match_error_;
            net_finish();
            if (!why.empty()) fx_.toast(why, true);
        } else if (stage == NetStage::Ended || stage == NetStage::Idle) {
            net_finish();
            leave_mission();
            loading_frames_ = 0;
            load_plan_.reset();
            router_.replace(ScreenId::Lan);
        } else if (!load_plan_.steps.empty()) {
            net_->set_progress(int(load_plan_.done * 100 / load_plan_.steps.size()));
        }
        return;
    }
    if (!router_.contains(ScreenId::Lan)) {
        net_browse(false);
        if (stage == NetStage::Joining || stage == NetStage::Lobby || stage == NetStage::Loading) net_->close();
        return;
    }
    if (stage == NetStage::Loading) net_begin_loading();
}

void FrontEnd::net_begin_loading() {
    const NetStart& s = net_->start();
    const int map = net_find_map(s.map_name, s.map_sha256);
    if (map < 0 || s.players.size() < 2) {
        net_->close();
        fx_.toast("The match could not be started", true);
        return;
    }
    std::vector<MeleeSlot> slots;
    bool shared = false;
    for (std::size_t i = 0; i < s.players.size(); ++i) {
        const NetPlayer& p = s.players[i];
        MeleeSlot sl;
        sl.race = resolve_lobby_race(p.race, s.seed, int(i));
        sl.controller = p.human ? MeleeSlot::Controller::Human : MeleeSlot::Controller::AI;
        sl.difficulty = p.human ? 0 : std::max(1, p.difficulty);
        sl.team = p.team;
        for (const MeleeSlot& o : slots) shared = shared || (o.team >= 0 && o.team == sl.team);
        slots.push_back(sl);
    }
    if (!shared)
        for (MeleeSlot& sl : slots) sl.team = -1;
    leave_mission();
    drop_pending_replay();
    net_browse(false);
    slots_ = std::move(slots);
    sel_map_ = map;
    match_seed_ = s.seed;
    match_error_.clear();
    loading_frames_ = 0;
    load_plan_.reset();
    net_setup_was_ = setup_screen_;
    setup_screen_ = ScreenId::Lan;
    net_match_ = true;
    router_.unwind_to(ScreenId::Lan);
    router_.replace(ScreenId::Loading);
}

void FrontEnd::net_config(MeleeGameConfig& cfg) const {
    if (!net_match_ && !replay_pending_) return;
    std::vector<int> humans;
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].controller == MeleeSlot::Controller::Human) humans.push_back(int(i));
    if (net_match_ || humans.size() > 1) cfg.human_slots = std::move(humans);
    if (!net_match_) return;
    cfg.human_player = net_->start().local_player;
    cfg.ai_difficulty = MeleeGameConfig{}.ai_difficulty;
}

void FrontEnd::net_attach() {
    if (!net_match_) return;
    const NetStart& s = net_->start();
    for (std::size_t i = 0; i < s.players.size(); ++i)
        if (s.players[i].human) skirmish_->set_player_name(int(i), s.players[i].name);
    skirmish_->set_pause_actions(nullptr, nullptr);
    skirmish_->set_reveal_map(false);
    skirmish_->attach_net(net_);
    net_ui_ = shell::UiState{};
    net_->loaded(data::sim_data_hash(cat_));
}

void FrontEnd::net_finish() {
    if (!net_match_) return;
    net_match_ = false;
    setup_screen_ = net_setup_was_;
    if (skirmish_) skirmish_->attach_net(nullptr);
    if (net_->stage() != NetStage::Ended) net_->leave();
}

bool FrontEnd::net_window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                          std::vector<std::uint8_t>* out, float dt_ms, shell::Rect* covered) {
    if (!net_match_ || !skirmish_ || router_.top() != ScreenId::InGame || !view_w || !view_h) return false;
    const NetStatus st = net_->status();
    const std::vector<NetPlayer>& players = net_->start().players;
    std::string title, body;
    bool drop = false, leave = false, resume = false;
    if (net_->stage() == NetStage::Ended || st.lost) {
        title = st.lost ? "CONNECTION LOST" : "MATCH NOT STARTED";
        body = net_->message();
        leave = true;
    } else if (st.desync) {
        title = "MATCH OUT OF STEP";
        body = "The players' games no longer agree. The match is paused.";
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
            body += players[std::size_t(r.player)].name + " (" + std::to_string(int(r.ms / 1000.0)) + " s)";
        }
        drop = st.can_drop;
    } else if (st.paused && st.pause_player >= 0 && std::size_t(st.pause_player) < players.size()) {
        title = "PAUSED BY " + players[std::size_t(st.pause_player)].name;
        body = "Pause " + std::to_string(st.pauses_used) + " of " + std::to_string(st.pauses_max);
        if (!st.can_resume) body += ". You may resume in " + std::to_string(int(st.resume_wait_ms / 1000.0) + 1) + " s";
        resume = st.can_resume;
    } else {
        return false;
    }
    shell::Faces faces;
    faces.face[0] = &overlay_font_;
    faces.face[1] = &overlay_font_ext_;
    faces.face[2] = &overlay_font_bold_;
    shell::Ui ui(pass, view_w, view_h, in, out, fx_, net_ui_, faces, dt_ms);
    const bool buttons = drop || leave || resume;
    const shell::Rect box = ui.at(716.0f, 220.0f, 700.0f, buttons ? 220.0f : 130.0f);
    if (covered) *covered = box;
    ui.fill(box, v2::kSurface1);
    ui.edge(box, v2::kLine3);
    ui.text(ui.at(740.0f, 236.0f, 652.0f, 40.0f), title, v2::kH3, v2::kTextHi, shell::Align::Centre);
    ui.text(ui.at(740.0f, 286.0f, 652.0f, 36.0f), body, v2::kSmall, v2::kTextBody, shell::Align::Centre);
    if (drop && ui.button("net/drop", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Drop player")) net_->drop_lagging();
    if (resume && ui.button("net/resume", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Resume")) net_->request_pause(false);
    return leave && ui.button("net/leave", ui.at(916.0f, 352.0f, 300.0f, 64.0f), "Leave match");
}

bool FrontEnd::net_window_input(render::InputState& in, float dt_ms) {
    if (!net_match_) return false;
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
    if (net_match_ && out.size() == std::size_t(view_w) * view_h * 4)
        net_window(shell::Pass::Paint, view_w, view_h, nullptr, &out, 0.0f, nullptr);
}

}

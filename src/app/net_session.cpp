#include "omc/app/net_session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>

#include "omc/app/game_clock.hpp"
#include "omc/net/wire.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kMaxLinks = 16;
constexpr std::size_t kMaxQueuedTurns = 64;
constexpr double kLagSendMs = 500.0;
constexpr double kHoldWindow = 3.0;

double ticks_per_second(int speed) {
    const int last = int(GameClock::Speed::Faster);
    return double(sim::World::kTicksPerSecond) *
           GameClock::multiplier(GameClock::Speed(std::max(0, std::min(speed, last))));
}

bool wire_shape(const std::string& id, std::int32_t player, sim::Unit& out) {
    if (id.empty()) return false;
    out = sim::Unit{};
    out.catalog_id = id;
    out.player = player;
    return true;
}

bool command_ok(const net::NetCommand& c) {
    if (c.kind != net::NetCommandKind::Game) return c.bytes.empty();
    TimedOrder t;
    return net::decode_wire_order(c.bytes.data(), c.bytes.size(), wire_shape, t) &&
           net::wire_order_well_formed(t, c.slot);
}

net::SlotController controller_of(NetSlotKind k) {
    switch (k) {
        case NetSlotKind::Closed: return net::SlotController::Closed;
        case NetSlotKind::Computer: return net::SlotController::Ai;
        case NetSlotKind::Human: return net::SlotController::Human;
        case NetSlotKind::Open: break;
    }
    return net::SlotController::Open;
}

NetSlotKind kind_of(net::SlotController c) {
    switch (c) {
        case net::SlotController::Closed: return NetSlotKind::Closed;
        case net::SlotController::Ai: return NetSlotKind::Computer;
        case net::SlotController::Human: return NetSlotKind::Human;
        case net::SlotController::Open: break;
    }
    return NetSlotKind::Open;
}

NetMapState map_state_of(net::MapStatus m) {
    switch (m) {
        case net::MapStatus::Missing: return NetMapState::Missing;
        case net::MapStatus::WrongHash: return NetMapState::Different;
        case net::MapStatus::Ready: return NetMapState::Ready;
        case net::MapStatus::Unknown: break;
    }
    return NetMapState::Unknown;
}

const char* refusal_text(net::LobbyRefusal r) {
    switch (r) {
        case net::LobbyRefusal::InProgress: return "The game is already starting";
        case net::LobbyRefusal::LobbyFull: return "The lobby is full";
        case net::LobbyRefusal::AlreadyJoined: return "This player is already in the lobby";
        case net::LobbyRefusal::TooFast: return "Too many requests were sent to the host";
        case net::LobbyRefusal::Kicked: return "The host removed you from the lobby";
        case net::LobbyRefusal::DataDiffers: return "This map gives different game data on the players' PCs";
        default: return "The host refused the connection";
    }
}

}

NetSession::NetSession(NetSessionConfig cfg) : cfg_(std::move(cfg)) {
    if (cfg_.discovery.sweep_ms <= 0.0) cfg_.discovery.sweep_ms = 2000.0;
}

NetSession::~NetSession() {
    leave_before_exit();
    close();
}

void NetSession::leave_before_exit() {
    if (stage_ != NetStage::Playing || lost_ || cfg_.exit_wait_ms <= 0.0) return;
    using Clock = std::chrono::steady_clock;
    const Clock::time_point begin = Clock::now();
    const double from = now_;
    leave();
    while (stage_ != NetStage::Idle) {
        const double waited = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        if (waited >= cfg_.exit_wait_ms) return;
        pump(from + waited);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

std::int64_t NetSession::wall_clock() const {
    return std::int64_t(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

void NetSession::close_links() {
    links_.clear();
    uplink_.reset();
    listener_.reset();
    beacon_.reset();
    lobby_host_.reset();
    lobby_client_.reset();
    turn_host_.reset();
}

void NetSession::close() {
    if (lobby_host_ && stage_ != NetStage::Playing) {
        lobby_host_->close();
        for (const net::LobbyOut& o : lobby_host_->take_out()) {
            const auto it = links_.find(o.peer);
            if (it != links_.end()) it->second.tcp->send(o.frame.type, o.frame.body);
        }
        for (auto& [id, l] : links_) l.tcp->pump(now_);
    } else if (lobby_client_ && uplink_ && stage_ != NetStage::Playing && stage_ != NetStage::Ended) {
        lobby_client_->leave();
        for (const net::Frame& f : lobby_client_->take_out()) uplink_->send(f.type, f.body);
        uplink_->pump(now_);
    }
    close_links();
    turns_.reset();
    unconfirmed_.clear();
    watch_.clear();
    present_.clear();
    lag_.clear();
    chat_.clear();
    message_.clear();
    looked_up_ = {};
    map_reported_ = false;
    leaving_ = false;
    stage_ = NetStage::Idle;
}

void NetSession::fail(const std::string& why) {
    close_links();
    message_ = why;
    stage_ = NetStage::Ended;
}

void NetSession::lose(const std::string& why) {
    if (decided_ || lost_) return;
    lost_ = true;
    message_ = why;
}

bool NetSession::browse(bool on) {
    browser_.reset();
    if (!on) return true;
    browser_ = std::make_unique<net::DiscoveryClient>(cfg_.discovery);
    if (browser_->open()) return true;
    browser_.reset();
    return false;
}

std::vector<NetGameRow> NetSession::games() const {
    std::vector<NetGameRow> out;
    if (!browser_) return out;
    for (const net::GameEntry& e : browser_->games()) {
        NetGameRow r;
        r.address = e.address;
        r.port = e.info.game_port;
        r.host_name = e.info.host_name;
        r.map_name = e.info.map_name;
        r.used = e.info.used_slots;
        r.total = e.info.total_slots;
        r.same_build = compare_session_identity(e.info.build, cfg_.identity, false).empty();
        out.push_back(std::move(r));
    }
    return out;
}

bool NetSession::still_serving() {
    if (!leaving_ || decided_ || lost_) return false;
    message_ = "Your last match is still running for the other players";
    return true;
}

bool NetSession::host(const NetHostSetup& setup) {
    if (still_serving()) return false;
    close();
    listener_ = std::make_unique<omc::platform::TcpListener>();
    if (!listener_->open(cfg_.listen_address, cfg_.game_port) && !listener_->open(cfg_.listen_address, 0)) {
        fail("The game port could not be opened");
        return false;
    }
    net::LobbyHostConfig c;
    c.identity = cfg_.identity;
    c.player_name = cfg_.player_name;
    c.uid = cfg_.uid;
    c.host_seed = cfg_.host_seed;
    c.map_name = setup.map_name;
    c.map_sha256 = setup.map_sha256;
    c.speed = std::uint8_t(std::max(0, std::min(setup.speed, int(GameClock::Speed::Faster))));
    c.turn.turn_ticks = cfg_.turn_ticks;
    c.turn.turn_interval_us =
        std::uint32_t(net::TurnConfig::interval_for(cfg_.turn_ticks, ticks_per_second(c.speed)) * 1000.0);
    c.slots = std::size_t(std::max(2, setup.slots));
    c.countdown_ms = cfg_.countdown_ms;
    c.load_limit_ms = cfg_.load_limit_ms;
    lobby_host_ = std::make_unique<net::LobbyHost>(c);
    beacon_info_ = net::GameInfo{};
    beacon_info_.game_id = net::start_seed(cfg_.host_seed, {cfg_.uid});
    beacon_info_.host_name = cfg_.player_name;
    beacon_info_.map_name = setup.map_name;
    beacon_info_.map_sha256 = setup.map_sha256;
    beacon_info_.used_slots = 1;
    beacon_info_.total_slots = std::uint8_t(c.slots);
    beacon_info_.game_port = listener_->port();
    beacon_info_.build = cfg_.identity;
    beacon_ = std::make_unique<net::DiscoveryHost>(cfg_.discovery);
    if (!beacon_->open(beacon_info_, now_)) {
        beacon_.reset();
        chat_.push_back("The lobby cannot be announced; others can still join by address");
    }
    stage_ = NetStage::Lobby;
    return true;
}

bool NetSession::join(const std::string& address, std::uint16_t port) {
    if (still_serving()) return false;
    close();
    omc::platform::TcpSocket s = omc::platform::TcpSocket::begin_connect(address, port ? port : net::kDefaultGamePort);
    if (!s.valid()) {
        fail("The address could not be reached");
        return false;
    }
    net::LinkTimings timings = cfg_.timings;
    timings.silence_ms = cfg_.lobby_silence_ms;
    uplink_ = std::make_unique<net::TcpLink>(std::move(s), now_, timings);
    net::LobbyClientConfig c;
    c.identity = cfg_.identity;
    c.player_name = cfg_.player_name;
    c.uid = cfg_.uid;
    lobby_client_ = std::make_unique<net::LobbyClient>(c);
    stage_ = NetStage::Joining;
    return true;
}

NetLobbyView NetSession::lobby() const {
    NetLobbyView v;
    const net::LobbyState* s = lobby_host_ ? &lobby_host_->state() : lobby_client_ ? &lobby_client_->state() : nullptr;
    if (!s) return v;
    v.host = lobby_host_ != nullptr;
    v.slot = lobby_host_ ? int(lobby_host_->local_slot()) : int(lobby_client_->slot());
    v.port = int(listen_port());
    v.map_name = s->map_name;
    v.speed = s->speed;
    v.countdown = lobby_host_ ? lobby_host_->countdown() : lobby_client_->countdown();
    for (const net::LobbySlot& l : s->slots) {
        NetSlotRow r;
        r.kind = kind_of(l.controller);
        r.name = l.name;
        r.race = l.race;
        r.team = l.team;
        r.difficulty = l.difficulty;
        r.ready = l.ready;
        r.map = map_state_of(l.map);
        v.slots.push_back(std::move(r));
    }
    return v;
}

void NetSession::set_race(int slot, LobbyRace race) {
    if (slot < 0) return;
    const net::LobbyRequest q = net::LobbyRequest::set_race(std::uint8_t(slot), race);
    if (lobby_host_) lobby_host_->request(q);
    else if (lobby_client_) lobby_client_->request(q);
}

void NetSession::set_team(int slot, int team) {
    if (slot < 0) return;
    const net::LobbyRequest q = net::LobbyRequest::set_team(std::uint8_t(slot), std::int8_t(team));
    if (lobby_host_) lobby_host_->request(q);
    else if (lobby_client_) lobby_client_->request(q);
}

void NetSession::set_ready(bool ready) {
    if (lobby_host_) lobby_host_->request(net::LobbyRequest::set_ready(lobby_host_->local_slot(), ready));
    else if (lobby_client_) lobby_client_->request(net::LobbyRequest::set_ready(lobby_client_->slot(), ready));
}

void NetSession::set_slot(int slot, NetSlotKind kind, int difficulty) {
    if (slot < 0) return;
    if (kind == NetSlotKind::Human) {
        const net::LobbyRequest q = net::LobbyRequest::take_slot(std::uint8_t(slot));
        if (lobby_host_) lobby_host_->request(q);
        else if (lobby_client_) lobby_client_->request(q);
        return;
    }
    if (lobby_host_)
        lobby_host_->request(net::LobbyRequest::set_controller(std::uint8_t(slot), controller_of(kind),
                                                               std::uint8_t(std::max(0, difficulty))));
}

void NetSession::kick(int slot) {
    if (lobby_host_ && slot >= 0) lobby_host_->kick(std::uint8_t(slot));
}

void NetSession::say(const std::string& text) {
    if (lobby_host_) lobby_host_->chat(text);
    else if (lobby_client_) lobby_client_->chat(text);
}

void NetSession::start_match() {
    if (!lobby_host_ || stage_ != NetStage::Lobby) return;
    int seated = 0, first_team = -1;
    bool two_sides = false;
    for (const net::LobbySlot& s : lobby_host_->state().slots) {
        if (s.controller != net::SlotController::Human && s.controller != net::SlotController::Ai) continue;
        if (seated > 0 && (s.team < 0 || s.team != first_team)) two_sides = true;
        if (seated++ == 0) first_team = s.team;
    }
    if (seated < 2 || !two_sides) {
        chat_.push_back("The match needs at least two sides");
        return;
    }
    const net::LobbyRefusal r = lobby_host_->start(now_, wall_clock());
    if (r == net::LobbyRefusal::PlayersNotReady) chat_.push_back("Not every player is ready");
}

void NetSession::cancel_start() {
    if (lobby_host_) lobby_host_->cancel_start();
}

void NetSession::set_progress(int percent) {
    const std::uint8_t p = std::uint8_t(std::max(0, std::min(percent, 100)));
    if (lobby_host_) lobby_host_->set_progress(p);
    else if (lobby_client_) lobby_client_->set_progress(p);
}

void NetSession::loaded(std::uint64_t data_hash) {
    if (lobby_host_) lobby_host_->loaded(data_hash);
    else if (lobby_client_) lobby_client_->loaded(data_hash);
}

void NetSession::add_chat(const std::vector<net::ChatLine>& lines, const net::LobbyState& state) {
    for (const net::ChatLine& c : lines) {
        const std::string who = c.slot < state.slots.size() ? state.slots[c.slot].name : std::string();
        if (chat_.size() >= net::kMaxStoredChat) chat_.erase(chat_.begin());
        chat_.push_back(who + ": " + c.text);
    }
}

void NetSession::pump(double now_ms) {
    now_ = now_ms;
    pump_browser();
    if (leaving_) {
        const bool told = std::find(present_.begin(), present_.end(), start_.local_player) == present_.end();
        const bool busy = (uplink_ && !uplink_->closed() && !told) || !links_.empty();
        const bool serving = turn_host_ && !decided_ && !lost_ && present_.size() > 1;
        if (serving) leave_end_ = std::max(leave_end_, now_ + cfg_.linger_ms);
        if (!busy || (now_ >= leave_end_ && !serving)) {
            close();
            return;
        }
    }
    if (lobby_host_) pump_host();
    else if (uplink_ || lobby_client_) pump_client();
    if (stage_ == NetStage::Playing) pump_match();
}

void NetSession::pump_browser() {
    if (browser_) browser_->pump(now_);
}

void NetSession::pump_host() {
    if (listener_)
        for (omc::platform::TcpSocket s = listener_->accept_one(); s.valid(); s = listener_->accept_one()) {
            if (links_.size() >= kMaxLinks || stage_ != NetStage::Lobby) continue;
            net::LinkTimings timings = cfg_.timings;
            timings.silence_ms = cfg_.lobby_silence_ms;
            Link l;
            l.tcp = std::make_unique<net::TcpLink>(std::move(s), now_, timings);
            links_.emplace(next_link_++, std::move(l));
        }
    std::vector<std::int32_t> gone;
    for (auto& [id, l] : links_) {
        l.tcp->pump(now_);
        net::Frame f;
        while (l.tcp->take(f))
            if (!l.closing && !lobby_host_->receive(id, f)) host_frame(l, f);
        if (l.closing && now_ >= l.close_at) l.tcp->close("done");
        if (l.tcp->closed()) gone.push_back(id);
    }
    for (const std::int32_t id : gone) {
        lobby_host_->disconnected(id);
        const int player = links_[id].player;
        links_.erase(id);
        if (player >= 0) link_lost(player);
    }
    lobby_host_->pump(now_);
    follow_lobby();
    if (!lobby_host_) return;
    for (const net::LobbyOut& o : lobby_host_->take_out()) {
        const auto it = links_.find(o.peer);
        if (it == links_.end()) continue;
        it->second.tcp->send(o.frame.type, o.frame.body);
        if (o.last) {
            it->second.closing = true;
            it->second.close_at = now_ + cfg_.linger_ms;
        }
    }
    add_chat(lobby_host_->take_chat(), lobby_host_->state());
    if (beacon_) {
        const net::SlotCount n = net::count_slots(lobby_host_->state());
        beacon_info_.used_slots = n.used;
        beacon_info_.total_slots = std::max<std::uint8_t>(1, n.total);
        beacon_->update(beacon_info_);
        beacon_->pump(now_);
    }
}

void NetSession::follow_lobby() {
    if (stage_ == NetStage::Lobby && lobby_host_->phase() == net::LobbyPhase::Loading) {
        beacon_.reset();
        listener_.reset();
        enter_loading(lobby_host_->start_message(), lobby_host_->local_slot());
        for (auto& [id, l] : links_) {
            const int slot = lobby_host_->slot_of(id);
            l.player = slot >= 0 ? slot_player_[std::size_t(slot)] : -1;
            l.tcp->set_silence_ms(cfg_.match_silence_ms);
        }
    }
    if (stage_ == NetStage::Loading && lobby_host_->phase() == net::LobbyPhase::Playing)
        enter_match(lobby_host_->start_status());
    if (stage_ == NetStage::Loading && !lobby_host_->differing().empty()) {
        std::string names;
        for (const std::uint8_t slot : lobby_host_->differing())
            names += (names.empty() ? "" : ", ") + lobby_host_->state().slots[slot].name;
        message_ = "This map gives different game data on the PC of " + names;
        stage_ = NetStage::Ended;
    }
}

void NetSession::pump_client() {
    if (!uplink_) return;
    uplink_->pump(now_);
    net::Frame f;
    while (uplink_ && uplink_->take(f)) {
        if (!lobby_client_->receive(f)) client_frame(f);
        follow_client();
    }
    if (!uplink_) return;
    lobby_client_->pump(now_);
    follow_client();
    if (!uplink_) return;
    for (const net::Frame& o : lobby_client_->take_out()) uplink_->send(o.type, o.body);
    add_chat(lobby_client_->take_chat(), lobby_client_->state());
    if (!uplink_->closed()) return;
    if (stage_ == NetStage::Playing) {
        uplink_.reset();
        host_gone();
    } else {
        fail(stage_ == NetStage::Joining ? "The host does not answer" : "The connection to the host was lost");
    }
}

void NetSession::follow_client() {
    const net::LobbyPhase phase = lobby_client_->phase();
    if (phase == net::LobbyPhase::Closed) {
        std::string why = lobby_client_->closed_reason() == "host left" ? "The host closed the lobby"
                                                                        : "The host refused the connection";
        if (!lobby_client_->identity_refusals().empty())
            why = describe_refusal(lobby_client_->identity_refusals().front());
        else if (lobby_client_->last_refusal().closing)
            why = refusal_text(lobby_client_->last_refusal().reason);
        fail(why);
        return;
    }
    if (phase == net::LobbyPhase::Lobby) {
        stage_ = NetStage::Lobby;
        const core::Sha256Digest& sha = lobby_client_->state().map_sha256;
        if (!map_reported_ || sha != looked_up_) {
            map_reported_ = true;
            looked_up_ = sha;
            const bool have = lookup_ && lookup_(lobby_client_->state().map_name, sha);
            lobby_client_->report_map(net::MapReport{have, sha});
        }
    }
    if (phase == net::LobbyPhase::Loading && stage_ != NetStage::Loading) {
        enter_loading(lobby_client_->start_message(), lobby_client_->slot());
        uplink_->set_silence_ms(cfg_.match_silence_ms);
    }
    if (phase == net::LobbyPhase::Playing && stage_ == NetStage::Loading) enter_match(lobby_client_->start_status());
}

void NetSession::enter_loading(const net::StartMsg& msg, int slot) {
    start_ = NetStart{};
    start_.seed = msg.seed;
    start_.map_name = msg.lobby.map_name;
    start_.map_sha256 = msg.lobby.map_sha256;
    start_.speed = msg.lobby.speed;
    start_.start_time = msg.start_time;
    slot_player_.assign(msg.lobby.slots.size(), -1);
    for (std::size_t i = 0; i < msg.lobby.slots.size(); ++i) {
        const net::LobbySlot& s = msg.lobby.slots[i];
        const bool human = s.controller == net::SlotController::Human;
        if (!human && s.controller != net::SlotController::Ai) continue;
        slot_player_[i] = int(start_.players.size());
        if (int(i) == slot) start_.local_player = slot_player_[i];
        NetPlayer p;
        p.name = s.name;
        p.human = human;
        p.race = s.race;
        p.team = s.team;
        p.difficulty = s.difficulty;
        start_.players.push_back(std::move(p));
    }
    turn_cfg_ = net::TurnConfig{};
    turn_cfg_.turn_ticks = msg.lobby.turn.turn_ticks;
    turn_cfg_.turn_interval_ms = double(msg.lobby.turn.turn_interval_us) / 1000.0;
    turn_cfg_.max_commands_per_slot = 512;
    turn_cfg_.max_bytes_per_slot = 24 * 1024;
    turn_cfg_.max_pauses_per_slot = cfg_.max_pauses;
    turn_cfg_.pause_hold_ms = cfg_.pause_hold_ms;
    turn_cfg_.max_queued_per_slot = int(cfg_.max_unconfirmed) + 64;
    tick_ms_ = 1000.0 / ticks_per_second(start_.speed);
    stage_ = NetStage::Loading;
}

void NetSession::open_turn_host(const std::vector<int>& players) {
    turn_host_ = std::make_unique<net::TurnHost>(turn_cfg_, players);
    turn_host_->install_validator(command_ok);
}

void NetSession::enter_match(const std::vector<net::StartStatus>& status) {
    std::vector<int> humans, late;
    for (std::size_t i = 0; i < status.size() && i < slot_player_.size(); ++i) {
        const int p = slot_player_[i];
        if (p < 0 || !start_.players[std::size_t(p)].human) continue;
        humans.push_back(p);
        if (status[i] != net::StartStatus::Started) late.push_back(p);
    }
    if (start_.local_player < 0 || std::find(late.begin(), late.end(), start_.local_player) != late.end()) {
        fail("The match did not load in time");
        return;
    }
    stage_ = NetStage::Playing;
    turns_ = std::make_unique<net::TurnClient>(turn_cfg_);
    present_ = standing_ = humans;
    plays_on_ = false;
    conceded_.clear();
    unconfirmed_.clear();
    watch_.clear();
    lag_.clear();
    ring_ = net::HashRing();
    notice_ = net::DesyncNotice{};
    next_seq_ = 0;
    stream_pauses_ = pauses_ = net::PauseBook{};
    decided_ = lost_ = desync_ = desync_sent_ = reported_ = lag_shown_ = false;
    accum_ms_ = 0.0;
    host_heard_ = now_;
    next_lag_send_ = 0.0;
    if (!lobby_host_) return;
    open_turn_host(humans);
    for (const int p : late) turn_host_->drop(p);
    turn_host_->start(now_);
}

void NetSession::host_frame(Link& link, const net::Frame& f) {
    if (link.player < 0 || !turn_host_) return;
    if (f.type == net::MsgType::Cmd) {
        net::NetCommand c;
        if (!net::decode_command(f.body, link.player, c)) {
            drop_player(link.player);
            return;
        }
        const net::SubmitResult r = turn_host_->submit(c);
        if (r == net::SubmitResult::Kicked || r == net::SubmitResult::Flood || r == net::SubmitResult::Gap)
            drop_player(link.player);
    } else if (f.type == net::MsgType::TurnDone) {
        net::TurnDone d;
        if (!net::decode_turn_done(f.body, d)) {
            drop_player(link.player);
            return;
        }
        turn_host_->acknowledge(link.player, d.turn, d.hash);
    }
}

void NetSession::client_frame(const net::Frame& f) {
    if (stage_ != NetStage::Playing || !turns_) return;
    if (f.type == net::MsgType::TurnMsg) {
        net::Turn t;
        if (!net::decode_turn(f.body, t) || !take_turn(std::move(t))) lose("The host sent a bad turn");
        host_heard_ = now_;
        lag_.clear();
    } else if (f.type == net::MsgType::Lag) {
        std::vector<net::SlotLag> rows;
        if (!net::decode_lag(f.body, rows)) return;
        lag_ = std::move(rows);
        host_heard_ = now_;
    } else if (f.type == net::MsgType::Desync) {
        if (net::decode_desync(f.body, notice_)) desync_ = true;
        host_heard_ = now_;
    } else if (f.type == net::MsgType::Leave) {
        lose("The host dropped you from the match");
    }
}

bool NetSession::take_turn(net::Turn t) {
    if (t.ticks != 0 && t.ticks != turn_cfg_.turn_ticks) return false;
    if (turns_->queued_turns() >= kMaxQueuedTurns) return false;
    for (const net::NetCommand& c : t.cmds) {
        if (c.slot < 0 || std::size_t(c.slot) >= start_.players.size()) return false;
        if ((c.kind == net::NetCommandKind::Pause || c.kind == net::NetCommandKind::Resume) &&
            !stream_pauses_.follow(c, now_, cfg_.max_pauses))
            return false;
        if (c.kind == net::NetCommandKind::Leave || c.kind == net::NetCommandKind::Surrender) conceded_.push_back(c.slot);
        if (c.kind == net::NetCommandKind::Leave || c.kind == net::NetCommandKind::Drop)
            present_.erase(std::remove(present_.begin(), present_.end(), c.slot), present_.end());
        if (c.slot == start_.local_player && c.kind != net::NetCommandKind::Drop)
            while (!unconfirmed_.empty() && unconfirmed_.front().seq <= c.seq) unconfirmed_.pop_front();
    }
    return turns_->receive(std::move(t));
}

void NetSession::submit(const net::NetCommand& c) {
    if (turn_host_) turn_host_->submit(c);
    else if (uplink_) uplink_->send(net::MsgType::Cmd, net::encode_command(c));
}

void NetSession::queue_command(net::NetCommandKind kind, std::vector<std::uint8_t> bytes) {
    if (!match_live()) return;
    if (kind == net::NetCommandKind::Game && (desync_ || unconfirmed_.size() >= cfg_.max_unconfirmed)) return;
    net::NetCommand c;
    c.slot = start_.local_player;
    c.seq = next_seq_++;
    c.kind = kind;
    c.bytes = std::move(bytes);
    unconfirmed_.push_back(c);
    submit(c);
}

void NetSession::send_order(const TimedOrder& t) {
    std::vector<std::uint8_t> bytes;
    net::encode_wire_order(t, bytes);
    queue_command(net::NetCommandKind::Game, std::move(bytes));
}

void NetSession::request_pause(bool on) {
    queue_command(on ? net::NetCommandKind::Pause : net::NetCommandKind::Resume, {});
}

void NetSession::surrender() { queue_command(net::NetCommandKind::Surrender, {}); }

void NetSession::leave() {
    if (leaving_) return;
    if (stage_ != NetStage::Playing) {
        close();
        return;
    }
    queue_command(net::NetCommandKind::Leave, {});
    leaving_ = true;
    leave_end_ = now_ + cfg_.linger_ms;
    if (links_.empty() && !uplink_) close();
}

void NetSession::send_all(net::MsgType type, const std::vector<std::uint8_t>& body, bool players_only) {
    for (auto& [id, l] : links_)
        if (!l.closing && (!players_only || l.player >= 0)) l.tcp->send(type, body);
}

void NetSession::drop_player(int player) {
    if (!turn_host_) return;
    turn_host_->drop(player);
    for (auto& [id, l] : links_)
        if (l.player == player && !l.closing) {
            l.tcp->send(net::MsgType::Leave, {});
            release_link(l);
        }
}

void NetSession::release_link(Link& l) {
    l.closing = true;
    l.close_at = now_ + cfg_.linger_ms;
    l.player = -1;
}

void NetSession::link_lost(int player) {
    if (stage_ == NetStage::Playing && turn_host_ && !decided_) turn_host_->drop(player);
}

void NetSession::host_gone() {
    if (!match_live()) return;
    uplink_.reset();
    std::vector<int> others;
    for (const int p : present_)
        if (p != start_.local_player && std::find(conceded_.begin(), conceded_.end(), p) == conceded_.end())
            others.push_back(p);
    if (desync_ || leaving_ || others.size() > (plays_on_ ? 1u : 0u)) {
        lose("The connection to the host was lost");
        return;
    }
    present_ = others;
    present_.push_back(start_.local_player);
    open_turn_host(present_);
    turn_host_->resume_at(turns_->expected_turn(), stream_pauses_.paused, start_.local_player,
                          unconfirmed_.empty() ? next_seq_ : unconfirmed_.front().seq);
    turn_host_->restore_pauses(stream_pauses_);
    for (const int p : others) turn_host_->drop(p);
    for (const net::NetCommand& c : unconfirmed_) turn_host_->submit(c);
    turn_host_->start(now_);
    lag_.clear();
}

double NetSession::drop_time() const {
    return present_.size() > 2 || plays_on_ ? cfg_.lag_auto_ms : std::min(cfg_.lag_drop_ms, cfg_.lag_auto_ms);
}

bool NetSession::alone_after_drop(int player) {
    const auto it = std::find(standing_.begin(), standing_.end(), player);
    if (it == standing_.end()) return false;
    standing_.erase(it);
    return standing_.size() == 1 && standing_.front() == start_.local_player;
}

bool NetSession::plays_on_alone(const NetGame& game) const {
    const sim::World& w = game.world();
    for (std::size_t i = 0; i < start_.players.size(); ++i) {
        const int p = int(i);
        if (!start_.players[i].human && !w.player(p).defeated && w.alive_count(p) > 0 &&
            w.alliance_key(p) != w.alliance_key(start_.local_player))
            return true;
    }
    return false;
}

void NetSession::watch_players() {
    if (!turn_host_) {
        if (now_ - host_heard_ >= drop_time()) host_gone();
        return;
    }
    const double limit = drop_time();
    std::vector<net::SlotLag> rows;
    for (const int p : present_) {
        if (p == start_.local_player || !turn_host_->playing(p)) continue;
        Watch& w = watch_.emplace(p, Watch{-1, now_, 0.0, {}}).first->second;
        const std::int64_t ack = turn_host_->last_ack(p);
        if (ack != w.ack || !turn_host_->waiting_for(p)) {
            w.ack = ack;
            w.since = now_;
        }
        w.held.note(now_, turn_host_->held_up_by(p), cfg_.lag_auto_ms * kHoldWindow);
        const double silent = now_ - w.since;
        const bool shown = silent >= cfg_.lag_show_ms ||
                           (w.held.within(now_, cfg_.lag_show_ms) > 0.0 &&
                            w.held.within(now_, cfg_.lag_show_ms * kHoldWindow) >= cfg_.lag_show_ms);
        w.lag = shown ? std::max(silent, w.held.within(now_, cfg_.lag_drop_ms * kHoldWindow)) : silent;
        if (silent >= limit || w.held.within(now_, cfg_.lag_auto_ms * kHoldWindow) >= cfg_.lag_auto_ms) drop_player(p);
        else if (shown) rows.push_back(net::SlotLag{p, std::uint32_t(w.lag)});
    }
    lag_ = std::move(rows);
    if ((!lag_.empty() && now_ >= next_lag_send_) || (lag_.empty() && lag_shown_)) {
        next_lag_send_ = now_ + kLagSendMs;
        lag_shown_ = !lag_.empty();
        send_all(net::MsgType::Lag, net::encode_lag(lag_), true);
    }
}

void NetSession::pump_match() {
    if (!match_live()) return;
    if (!turn_host_) {
        watch_players();
        if (!turn_host_) return;
    }
    if (turn_host_->desync_halted() && !desync_sent_) {
        desync_sent_ = desync_ = true;
        notice_ = turn_host_->desync();
        send_all(net::MsgType::Desync, net::encode_desync(notice_), true);
    }
    for (net::Turn& t : turn_host_->poll(now_)) {
        send_all(net::MsgType::TurnMsg, net::encode_turn(t), true);
        if (leaving_) {
            for (const net::NetCommand& c : t.cmds)
                if (c.kind == net::NetCommandKind::Leave || c.kind == net::NetCommandKind::Drop)
                    present_.erase(std::remove(present_.begin(), present_.end(), c.slot), present_.end());
        } else {
            take_turn(std::move(t));
        }
    }
    for (auto& [id, l] : links_)
        if (l.player >= 0 && !turn_host_->playing(l.player)) release_link(l);
    watch_players();
}

NetStatus NetSession::status() const {
    NetStatus s;
    s.running = stage_ == NetStage::Playing;
    s.paused = pauses_.paused;
    s.pauses_max = cfg_.max_pauses;
    s.desync = desync_;
    s.lost = lost_;
    s.decided = decided_;
    if (!match_live()) return s;
    s.can_pause = pauses_.may_pause(start_.local_player, cfg_.max_pauses);
    s.can_resume = pauses_.may_resume(start_.local_player, now_, cfg_.pause_hold_ms);
    s.pauses_used = pauses_.count(pauses_.paused ? pauses_.by : start_.local_player);
    if (pauses_.paused) {
        s.pause_player = pauses_.by;
        s.resume_wait_ms = s.can_resume ? 0.0 : pauses_.since + cfg_.pause_hold_ms - now_;
    }
    for (const net::SlotLag& l : lag_) {
        s.lag.push_back(NetLagRow{l.slot, double(l.ms)});
        if (turn_host_ && l.ms >= cfg_.lag_drop_ms) s.can_drop = true;
    }
    const double quiet = now_ - host_heard_;
    if (!turn_host_ && quiet >= cfg_.lag_show_ms) {
        int host_player = -1;
        for (const int p : present_)
            if (p != start_.local_player && host_player < 0) host_player = p;
        s.lag.assign(1, NetLagRow{host_player, quiet});
        s.can_drop = quiet >= cfg_.lag_drop_ms;
    }
    return s;
}

void NetSession::drop_lagging() {
    if (!match_live()) return;
    if (!turn_host_) {
        if (now_ - host_heard_ >= cfg_.lag_drop_ms) host_gone();
        return;
    }
    std::vector<int> late;
    for (const auto& [p, w] : watch_)
        if (turn_host_->playing(p) && w.lag >= cfg_.lag_drop_ms) late.push_back(p);
    for (const int p : late) drop_player(p);
}

void NetSession::apply(NetGame& game, const net::Turn& t) {
    for (const net::NetCommand& c : t.cmds) {
        if (lost_) return;
        if (c.kind == net::NetCommandKind::Leave || c.kind == net::NetCommandKind::Surrender)
            standing_.erase(std::remove(standing_.begin(), standing_.end(), c.slot), standing_.end());
        if (c.kind == net::NetCommandKind::Pause || c.kind == net::NetCommandKind::Resume)
            pauses_.follow(c, now_, cfg_.max_pauses);
        if (desync_) continue;
        if (c.kind == net::NetCommandKind::Game) {
            TimedOrder o;
            const auto make = [&game](const std::string& id, std::int32_t player, sim::Unit& out) {
                return game.make(id, player, out);
            };
            if (net::decode_wire_order(c.bytes.data(), c.bytes.size(), make, o) &&
                net::wire_order_well_formed(o, c.slot))
                game.execute(c.slot, o);
        } else if (c.kind == net::NetCommandKind::Surrender) {
            game.player_left(c.slot, NetExit::Surrendered);
        } else if (c.kind == net::NetCommandKind::Leave) {
            game.player_left(c.slot, NetExit::Left);
        } else if (c.kind == net::NetCommandKind::Drop) {
            if (alone_after_drop(c.slot) && !plays_on_alone(game) && !game.decided()) {
                lose("The connection to " + start_.players[std::size_t(c.slot)].name + " was lost");
                return;
            }
            game.player_left(c.slot, NetExit::Dropped);
        }
    }
}

void NetSession::send_acks() {
    for (const net::TurnAck& a : turns_->take_acks()) {
        if (turn_host_) turn_host_->acknowledge(start_.local_player, a.turn, a.hash);
        else if (uplink_) uplink_->send(net::MsgType::TurnDone, net::encode_turn_done(net::TurnDone{a.turn, a.hash}));
    }
}

int NetSession::advance(NetGame& game, double dt_ms) {
    if (!match_live() || !turns_) return 0;
    plays_on_ = plays_on_alone(game);
    if (!pauses_.paused) accum_ms_ = std::min(accum_ms_ + std::max(0.0, dt_ms), tick_ms_ * turn_cfg_.max_ticks_per_frame);
    const int want = turns_->frame_ticks(int(accum_ms_ / tick_ms_));
    int ran = 0;
    for (;;) {
        for (const net::Turn& t : turns_->take_due()) apply(game, t);
        if (lost_) break;
        if (!desync_ && game.decided()) {
            decided_ = true;
            break;
        }
        if (ran >= want || !turns_->can_step()) break;
        const bool ends = turns_->turn_ends();
        game.tick();
        ++ran;
        const std::uint64_t hash = ends ? game.state_hash() : 0;
        turns_->stepped(hash);
        if (ends) ring_.push(game.world().tick(), hash);
    }
    accum_ms_ = std::max(0.0, std::min(accum_ms_ - ran * tick_ms_, tick_ms_));
    send_acks();
    if (desync_ && !reported_ && !turns_->can_step() && turns_->backlog_ticks() == 0) write_report(game);
    return ran;
}

void NetSession::write_report(NetGame& game) {
    reported_ = true;
    if (cfg_.report_dir.empty()) return;
    const std::string dir = cfg_.report_dir + "/lan-" + std::to_string(start_.start_time) + "-player" +
                            std::to_string(start_.local_player + 1);
    net::DesyncReport r =
        net::build_desync_report(game.world(), notice_, start_.local_player, &ring_, nullptr, game.orders());
    r.local_hash = game.state_hash();
    if (net::write_desync_report(dir, r)) report_path_ = dir;
}

}

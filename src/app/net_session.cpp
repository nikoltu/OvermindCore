#include "omc/app/net_session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>
#include <utility>

#include "omc/session/game_clock.hpp"
#include "omc/net/wire.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kMaxLinks = 16;
constexpr std::size_t kMaxQueuedTurns = 64;
constexpr double kLagSendMs = 500.0;
constexpr double kHoldWindow = 3.0;
constexpr double kIdleLinkMs = 5000.0;
constexpr std::int32_t kReturnTicks = 32;

bool seats_old() {
    static const bool kOld = std::getenv("OMC_NET_SEATS_OLD") != nullptr;
    return kOld;
}

bool vote_old() {
    static const bool kOld = std::getenv("OMC_DROP_VOTE_OLD") != nullptr;
    return kOld;
}

bool rejoin_old() {
    static const bool kOld = std::getenv("OMC_REJOIN_OLD") != nullptr;
    return kOld;
}

bool limits_old() {
    static const bool kOld = std::getenv("OMC_NET_LIMITS_OLD") != nullptr;
    return kOld;
}

bool over_for_good(net::RejoinRefusal r) {
    switch (r) {
        case net::RejoinRefusal::WrongGame:
        case net::RejoinRefusal::BadToken:
        case net::RejoinRefusal::SeatClosed:
        case net::RejoinRefusal::IdentityDiffers:
        case net::RejoinRefusal::DataDiffers: return true;
        default: return false;
    }
}

const char* return_text(net::RejoinRefusal r) {
    switch (r) {
        case net::RejoinRefusal::WrongGame:
        case net::RejoinRefusal::BadToken:
        case net::RejoinRefusal::SeatClosed: return "Your seat in that match is no longer held";
        case net::RejoinRefusal::IdentityDiffers: return "That match runs another version of the client or its data";
        case net::RejoinRefusal::DataDiffers: return "This map gives different game data on this PC";
        case net::RejoinRefusal::Replaced: return "Another connection took your seat";
        case net::RejoinRefusal::TimedOut: return "The return to the match took too long";
        case net::RejoinRefusal::BadArchive: return "The record of the match arrived damaged";
        case net::RejoinRefusal::ReplayDiffers: return "The match does not play the same way on this PC";
        default: return "The host refused the return to the match";
    }
}

double ticks_per_second(int speed) {
    const int last = int(GameClock::Speed::Faster);
    return double(sim::World::kTicksPerSecond) *
           GameClock::multiplier(GameClock::Speed(std::max(0, std::min(speed, last))));
}

bool wire_shape(const UnitKnown& known, const std::string& id, std::int32_t player, sim::Unit& out) {
    if (id.empty() || (known && !net::wire_compact_old() && !known(id))) return false;
    out = sim::Unit{};
    out.catalog_id = id;
    out.player = player;
    return true;
}

bool command_ok(const UnitKnown& known, const net::NetCommand& c) {
    if (c.kind != net::NetCommandKind::Game) return c.bytes.empty();
    TimedOrder t;
    const auto shape = [&known](const std::string& id, std::int32_t player, sim::Unit& out) { return wire_shape(known, id, player, out); };
    return net::decode_wire_order(c.bytes.data(), c.bytes.size(), shape, t) &&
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
    if (!returns_on() || cfg_.return_path.empty()) return;
    std::ifstream in(omc::platform::u8path(cfg_.return_path), std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    net::ReturnNote n;
    if (net::decode_return_note(bytes, n)) note_ = std::move(n);
}

bool NetSession::returns_on() const { return !rejoin_old() && cfg_.seat_hold_ms > 0.0; }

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
    vote_.reset();
    keeper_.reset();
    returning_.reset();
    away_.clear();
    away_total_.clear();
    away_rows_.clear();
    tickets_due_ = away_sent_ = false;
    votes_.clear();
    votes_sent_.clear();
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
    host_address_ = address;
    host_port_ = port ? port : net::kDefaultGamePort;
    stage_ = NetStage::Joining;
    return true;
}

NetReturnOffer NetSession::return_offer() const {
    NetReturnOffer o;
    const std::int64_t age = wall_clock() - note_.saved_at;
    if (note_.ticket.slot < 0 || age < 0 || age > kReturnOfferSeconds) return o;
    o.available = true;
    o.address = note_.address;
    o.map_name = note_.map_name;
    return o;
}

void NetSession::keep_ticket(const net::RejoinTicket& t) {
    note_.ticket = t;
    note_.address = host_address_;
    note_.port = host_port_;
    note_.map_name = start_.map_name;
    note_.saved_at = wall_clock();
    if (cfg_.return_path.empty()) return;
    const std::vector<std::uint8_t> bytes = net::encode_return_note(note_);
    std::ofstream out(omc::platform::u8path(cfg_.return_path), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

void NetSession::forget_match() {
    if (note_.ticket.slot < 0) return;
    note_ = net::ReturnNote{};
    if (cfg_.return_path.empty()) return;
    std::error_code ignored;
    std::filesystem::remove(omc::platform::u8path(cfg_.return_path), ignored);
}

bool NetSession::return_to_match() {
    if (!return_offer().available || still_serving()) return false;
    close();
    omc::platform::TcpSocket s = omc::platform::TcpSocket::begin_connect(note_.address, note_.port);
    if (!s.valid()) {
        fail("The address could not be reached");
        return false;
    }
    net::LinkTimings timings = cfg_.timings;
    timings.silence_ms = cfg_.lobby_silence_ms;
    uplink_ = std::make_unique<net::TcpLink>(std::move(s), now_, timings);
    returning_ = std::make_unique<net::RejoinClient>(note_.ticket, net::Hello{cfg_.identity, cfg_.player_name});
    return_moves_ = returning_->moves();
    return_moved_ = -1.0;
    host_address_ = note_.address;
    host_port_ = note_.port;
    stage_ = NetStage::Joining;
    return true;
}

void NetSession::pump_return() {
    uplink_->pump(now_);
    net::Frame f;
    while (uplink_ && returning_ && uplink_->take(f)) {
        if (f.type == net::MsgType::LobbyRefuse || f.type == net::MsgType::Leave) {
            forget_match();
            fail(return_text(net::RejoinRefusal::WrongGame));
            return;
        }
        returning_->receive(f);
        if (returning_->stage() == net::RejoinStage::Loading && stage_ == NetStage::Joining) load_return();
        else if (returning_->stage() == net::RejoinStage::Done) finish_return();
    }
    if (!uplink_ || !returning_) return;
    for (const net::Frame& o : returning_->take_out()) uplink_->send(o.type, o.body);
    if (returning_->stage() == net::RejoinStage::Failed) {
        const net::RejoinRefusal why = returning_->reason();
        uplink_->pump(now_);
        if (over_for_good(why)) forget_match();
        fail(return_text(why));
        return;
    }
    if (uplink_->closed())
        fail(stage_ == NetStage::Joining ? "The host does not answer" : "The connection to the host was lost");
    else if (return_stalled() && !limits_old())
        fail(stage_ == NetStage::Joining ? "The host does not answer" : return_text(net::RejoinRefusal::TimedOut));
}

bool NetSession::return_stalled() {
    const std::uint64_t moves = returning_->moves();
    const net::RejoinStage at = returning_->stage();
    if (return_moved_ < 0.0 || moves != return_moves_ || at == net::RejoinStage::Loading || uplink_->connecting()) {
        return_moves_ = moves;
        return_moved_ = now_;
    }
    return now_ - return_moved_ >= (at == net::RejoinStage::Asking ? cfg_.lobby_silence_ms : cfg_.return_stall_ms);
}

void NetSession::load_return() {
    net::StartMsg msg;
    const net::RejoinAccept& a = returning_->accepted();
    if (!net::decode_start(a.start, msg) || msg.ruleset_hash != cfg_.identity.ruleset_hash) {
        forget_match();
        fail(return_text(net::RejoinRefusal::IdentityDiffers));
        return;
    }
    if (!lookup_ || !lookup_(msg.lobby.map_name, msg.lobby.map_sha256)) {
        fail("The map of that match is not on this computer");
        return;
    }
    if (!enter_loading(msg, -1)) return;
    if (std::size_t(a.slot) >= start_.players.size() || !start_.players[std::size_t(a.slot)].human) {
        forget_match();
        fail(return_text(net::RejoinRefusal::BadRequest));
        return;
    }
    start_.local_player = a.slot;
    uplink_->set_silence_ms(cfg_.match_silence_ms);
}

void NetSession::finish_return() {
    for (const net::Turn& t : returning_->pending())
        if (!note_turn(t)) {
            fail(return_text(net::RejoinRefusal::BadArchive));
            return;
        }
    turns_ = std::make_unique<net::TurnClient>(returning_->take_turns());
    next_seq_ = returning_->accepted().seat.next_seq;
    for (const net::TurnAck& a : returning_->take_acks())
        uplink_->send(net::MsgType::TurnDone, net::encode_turn_done(net::TurnDone{a.turn, a.hash}));
    returning_.reset();
    host_heard_ = now_;
    accum_ms_ = 0.0;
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
        r.colour = l.colour == net::kNoColour || seats_old() ? -1 : int(l.colour);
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
    if (!seats_old()) {
        const net::SeatFault fault = net::plan_seats(lobby_host_->state()).fault;
        if (fault != net::SeatFault::None) {
            chat_.push_back(fault == net::SeatFault::TooFewSides || fault == net::SeatFault::NobodySeated
                                ? "The match needs at least two sides"
                                : "The match cannot start with these seats");
            return;
        }
    }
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
    loaded_hash_ = data_hash;
    if (returning_) {
        std::vector<int> humans;
        for (std::size_t p = 0; p < start_.players.size(); ++p)
            if (start_.players[p].human) humans.push_back(int(p));
        reset_match(humans);
        returning_->loaded(data_hash, turn_cfg_);
        return;
    }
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
    else if (returning_ && uplink_) pump_return();
    else if (uplink_ || lobby_client_) pump_client();
    if (stage_ == NetStage::Playing) pump_match();
    if (keeper_) serve_returns();
    if (!lobby_host_ && !returning_ && (decided_ || desync_) && stage_ == NetStage::Playing) forget_match();
}

void NetSession::pump_browser() {
    if (browser_) browser_->pump(now_);
}

void NetSession::pump_host() {
    if (listener_ && stage_ != NetStage::Loading)
        for (omc::platform::TcpSocket s = listener_->accept_one(); s.valid(); s = listener_->accept_one()) {
            if (links_.size() >= kMaxLinks || (stage_ != NetStage::Lobby && !keeper_)) continue;
            net::LinkTimings timings = cfg_.timings;
            timings.silence_ms = cfg_.lobby_silence_ms;
            Link l;
            l.idle_since = now_;
            l.tcp = std::make_unique<net::TcpLink>(std::move(s), now_, timings);
            links_.emplace(next_link_++, std::move(l));
        }
    if (stage_ == NetStage::Playing) close_idle_links();
    std::vector<std::int32_t> gone;
    for (auto& [id, l] : links_) {
        if (stage_ != NetStage::Playing) l.idle_since = now_;
        l.tcp->pump(now_);
        net::Frame f;
        while (l.tcp->take(f)) {
            if (l.closing) continue;
            if (!l.direct && l.player < 0 && keeper_ && keeper_->receive(id, f, now_)) l.direct = true;
            else if (l.direct) {
                if (l.player >= 0 || !keeper_ || !keeper_->receive(id, f, now_)) host_frame(l, f);
            } else if (!lobby_host_->receive(id, f)) host_frame(l, f);
        }
        if (l.closing && now_ >= l.close_at) l.tcp->close("done");
        if (l.tcp->closed()) gone.push_back(id);
    }
    for (const std::int32_t id : gone) {
        lobby_host_->disconnected(id);
        if (keeper_) keeper_->disconnected(id);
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
        if (!returns_on()) listener_.reset();
        if (!enter_loading(lobby_host_->start_message(), lobby_host_->local_slot())) return;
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
        if (!lobby_client_ || !lobby_client_->receive(f)) client_frame(f);
        if (lobby_client_) follow_client();
    }
    if (!uplink_) return;
    if (lobby_client_) {
        lobby_client_->pump(now_);
        follow_client();
        if (!uplink_) return;
        for (const net::Frame& o : lobby_client_->take_out()) uplink_->send(o.type, o.body);
        add_chat(lobby_client_->take_chat(), lobby_client_->state());
    }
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
        if (!enter_loading(lobby_client_->start_message(), lobby_client_->slot())) return;
        uplink_->set_silence_ms(cfg_.match_silence_ms);
    }
    if (phase == net::LobbyPhase::Playing && stage_ == NetStage::Loading) enter_match(lobby_client_->start_status());
}

bool NetSession::enter_loading(const net::StartMsg& msg, int slot) {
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
    if (!seats_old()) {
        const net::SeatPlan plan = net::plan_seats(msg.lobby);
        if (plan.fault != net::SeatFault::None) {
            fail("The match cannot start with these seats");
            return false;
        }
        for (std::size_t p = 0; p < plan.seats.size(); ++p) {
            start_.players[p].team = plan.seats[p].team;
            start_.players[p].colour = plan.seats[p].colour;
        }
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
    return true;
}

void NetSession::open_turn_host(const std::vector<int>& players) {
    turn_host_ = std::make_unique<net::TurnHost>(turn_cfg_, players);
    turn_host_->install_validator([known = cfg_.unit_known](const net::NetCommand& c) { return command_ok(known, c); });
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
    forget_match();
    reset_match(humans);
    if (!lobby_host_) return;
    open_turn_host(humans);
    if (!vote_old())
        vote_ = std::make_unique<net::DropVote>(net::DropVoteConfig{cfg_.lag_drop_ms, cfg_.vote_clear_ms}, humans);
    for (const int p : late) {
        turn_host_->drop(p);
        if (vote_) vote_->remove(p);
    }
    turn_host_->start(now_);
    if (returns_on()) open_seat_keeper(humans, late);
}

void NetSession::open_seat_keeper(const std::vector<int>& humans, const std::vector<int>& late) {
    std::vector<std::int32_t> seats;
    for (const int p : humans)
        if (p != start_.local_player && std::find(late.begin(), late.end(), p) == late.end()) seats.push_back(p);
    net::RejoinHostConfig c;
    c.identity = cfg_.identity;
    c.start = net::encode_start(lobby_host_->start_message());
    c.data_hash = loaded_hash_;
    keeper_ = std::make_unique<net::RejoinHost>(
        std::move(c), net::MatchKeys::make(seats),
        [this](std::int32_t player, net::SeatState& out) { return seat_open(player, out); });
    tickets_due_ = true;
}

bool NetSession::seat_open(std::int32_t player, net::SeatState& out) {
    if (!match_live() || desync_ || !turn_host_ || !turn_host_->playing(player) || turn_host_->ending(player) ||
        std::find(conceded_.begin(), conceded_.end(), player) != conceded_.end())
        return false;
    for (auto& [id, l] : links_)
        if (l.player == player) release_link(l);
    away_.emplace(player, Away{now_, now_});
    if (vote_) vote_->set_away(player, true);
    turn_host_->wait_for(player, cfg_.others_wait);
    out.last_ack = turn_host_->last_ack(player);
    out.next_seq = turn_host_->next_seq(player);
    return true;
}

bool NetSession::hold_seat(int player) {
    net::SeatState ignored;
    return keeper_ && seat_open(player, ignored);
}

void NetSession::serve_returns() {
    if (!match_live() || desync_)
        for (std::size_t p = 0; p < start_.players.size(); ++p) keeper_->close_seat(int(p));
    if (tickets_due_) {
        tickets_due_ = false;
        for (auto& [id, l] : links_)
            if (l.player >= 0 && !l.closing)
                l.tcp->send(net::kMsgRejoinTicket, net::encode_ticket(keeper_->keys().ticket(l.player)));
    }
    keeper_->pump(now_);
    for (net::RejoinOut& o : keeper_->take_out()) {
        const auto it = links_.find(o.peer);
        if (it == links_.end() || it->second.closing) continue;
        it->second.tcp->send(o.frame.type, o.frame.body);
        if (o.last) release_link(it->second);
    }
    for (const net::RejoinEvent& e : keeper_->take_events()) {
        const auto it = links_.find(e.peer);
        if (it == links_.end()) continue;
        if (e.kind == net::RejoinEventKind::Started) it->second.tcp->set_silence_ms(cfg_.match_silence_ms);
        if (e.kind != net::RejoinEventKind::Returned) continue;
        it->second.player = e.slot;
        away_.erase(e.slot);
        if (vote_) vote_->set_away(e.slot, false);
        if (turn_host_) turn_host_->wait_for(e.slot, true);
        watch_.erase(e.slot);
    }
    send_away();
}

void NetSession::send_away() {
    if (!match_live()) return;
    away_rows_.clear();
    for (const auto& [p, a] : away_)
        away_rows_.push_back(net::AwaySeat{p, keeper_->serving(p), std::uint32_t(std::max(0.0, cfg_.seat_hold_ms - away_total_[p]))});
    if (away_rows_.empty() ? !away_sent_ : now_ < next_away_send_) return;
    away_sent_ = !away_rows_.empty();
    next_away_send_ = now_ + kLagSendMs;
    send_all(net::kMsgAwaySeats, net::encode_away(away_rows_), true);
}

void NetSession::reset_match(const std::vector<int>& humans) {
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
        const std::int64_t last = turn_host_->last_ack(link.player);
        if (!limits_old() && std::int64_t(d.turn) <= last) return;
        if (!limits_old() && turn_host_->playing(link.player) && std::int64_t(d.turn) != last + 1) {
            drop_player(link.player);
            return;
        }
        turn_host_->acknowledge(link.player, d.turn, d.hash);
        if (keeper_) keeper_->turn_hashed(d.turn, d.hash);
    } else if (f.type == net::MsgType::VoteCast && vote_) {
        net::VoteCast v;
        if (!net::decode_vote_cast(f.body, v)) drop_player(link.player);
        else vote_->cast(link.player, v);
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
    } else if (f.type == net::MsgType::VoteCases) {
        std::vector<net::VoteCase> rows;
        if (!net::decode_vote_cases(f.body, rows)) return;
        votes_ = std::move(rows);
        host_heard_ = now_;
    } else if (f.type == net::kMsgAwaySeats) {
        std::vector<net::AwaySeat> rows;
        if (net::decode_away(f.body, rows)) away_rows_ = std::move(rows);
        host_heard_ = now_;
    } else if (f.type == net::kMsgRejoinTicket) {
        net::RejoinTicket t;
        if (returns_on() && !leaving_ && (note_.ticket.slot < 0 || limits_old()) && net::decode_ticket(f.body, t) && t.slot == start_.local_player) keep_ticket(t);
    } else if (f.type == net::MsgType::Leave) {
        forget_match();
        lose("The host dropped you from the match");
    }
}

bool NetSession::take_turn(net::Turn t) {
    return turns_->queued_turns() < kMaxQueuedTurns && note_turn(t) && turns_->receive(std::move(t));
}

bool NetSession::note_turn(const net::Turn& t) {
    if (t.ticks != 0 && t.ticks != turn_cfg_.turn_ticks) return false;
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
    return true;
}

void NetSession::submit(const net::NetCommand& c) {
    if (turn_host_) turn_host_->submit(c);
    else if (uplink_) uplink_->send(net::MsgType::Cmd, net::encode_command(c));
}

bool NetSession::takes_orders() const {
    return match_live() && !returning_ && !desync_ && unconfirmed_.size() < cfg_.max_unconfirmed;
}

void NetSession::queue_command(net::NetCommandKind kind, std::vector<std::uint8_t> bytes) {
    if (!match_live() || returning_) return;
    if (kind == net::NetCommandKind::Game && !takes_orders()) return;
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
    if (stage_ != NetStage::Playing || returning_) {
        close();
        return;
    }
    if (match_live()) forget_match();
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
    if (vote_) vote_->remove(player);
    if (keeper_) keeper_->close_seat(player);
    away_.erase(player);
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
    if (stage_ == NetStage::Playing && turn_host_ && !decided_ && !hold_seat(player)) drop_player(player);
}

void NetSession::drop_absent() {
    if (!leaving_ || !turn_host_) return;
    std::vector<int> absent;
    for (const int p : present_) {
        if (p == start_.local_player || !turn_host_->playing(p)) continue;
        if (!away_.count(p)) return;
        absent.push_back(p);
    }
    for (const int p : absent) drop_player(p);
}

void NetSession::close_idle_links() {
    for (auto& [id, l] : links_) {
        if (l.player >= 0 || l.closing || (keeper_ && keeper_->serves_peer(id))) l.idle_since = now_;
        else if (now_ - l.idle_since >= kIdleLinkMs) l.tcp->close("no seat");
    }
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
    forget_match();
    away_rows_.clear();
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
    votes_.clear();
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
        const bool may_return = note_.ticket.slot >= 0 && !plays_on_;
        if (now_ - host_heard_ >= (may_return ? std::min(cfg_.lag_drop_ms, drop_time()) : drop_time())) host_gone();
        return;
    }
    const double limit = keeper_ ? cfg_.seat_hold_ms : drop_time();
    std::vector<net::SlotLag> rows;
    for (const int p : present_) {
        if (p == start_.local_player || !turn_host_->playing(p)) continue;
        if (const auto it = away_.find(p); it != away_.end()) {
            Away& a = it->second;
            double& total = away_total_[p];
            total += now_ - a.seen;
            a.seen = now_;
            if (vote_) vote_->observe(p, total, now_);
            if (total >= cfg_.seat_hold_ms) drop_player(p);
            else rows.push_back(net::SlotLag{p, std::uint32_t(now_ - a.since)});
            continue;
        }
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
        if (vote_) vote_->observe(p, w.lag, now_);
    }
    lag_ = std::move(rows);
    if ((!lag_.empty() && now_ >= next_lag_send_) || (lag_.empty() && lag_shown_)) {
        next_lag_send_ = now_ + kLagSendMs;
        lag_shown_ = !lag_.empty();
        send_all(net::MsgType::Lag, net::encode_lag(lag_), true);
    }
    settle_votes();
    send_votes();
}

void NetSession::settle_votes() {
    if (!vote_ || !turn_host_) return;
    for (const std::int32_t p : vote_->take_decided()) drop_player(p);
}

void NetSession::send_votes() {
    if (!vote_) return;
    std::vector<net::VoteCase> now = vote_->cases();
    std::vector<net::VoteCase> tally = now;
    for (net::VoteCase& c : tally) c.lag_ms = 0;
    if (tally == votes_sent_ && (now.empty() || now_ < next_vote_send_)) return;
    votes_sent_ = std::move(tally);
    next_vote_send_ = now_ + kLagSendMs;
    send_all(net::MsgType::VoteCases, net::encode_vote_cases(now), true);
}

std::vector<net::VoteCase> NetSession::vote_cases() const { return vote_ ? vote_->cases() : votes_; }

void NetSession::vote_drop(int player, bool drop) {
    if (!match_live() || leaving_) return;
    for (const net::VoteCase& c : vote_cases()) {
        if (int(c.accused) != player || !c.may_vote(start_.local_player)) continue;
        const net::VoteCast v{c.accused, c.round, drop};
        if (vote_) vote_->cast(start_.local_player, v);
        else if (uplink_) uplink_->send(net::MsgType::VoteCast, net::encode_vote_cast(v));
    }
    settle_votes();
}

void NetSession::pump_match() {
    if (!match_live() || returning_) return;
    if (!turn_host_) {
        watch_players();
        if (!turn_host_) return;
    }
    drop_absent();
    if (turn_host_->desync_halted() && !desync_sent_) {
        desync_sent_ = desync_ = true;
        notice_ = turn_host_->desync();
        send_all(net::MsgType::Desync, net::encode_desync(notice_), true);
    }
    for (net::Turn& t : turn_host_->poll(now_)) {
        send_all(net::MsgType::TurnMsg, net::encode_turn(t), true);
        if (keeper_) keeper_->turn_released(t);
        for (const net::NetCommand& c : t.cmds) {
            if (c.kind != net::NetCommandKind::Leave && c.kind != net::NetCommandKind::Drop) continue;
            if (vote_) vote_->remove(c.slot);
            if (keeper_) keeper_->close_seat(c.slot);
        }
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
    s.running = stage_ == NetStage::Playing && !returning_;
    if (stage_ == NetStage::Playing && returning_) {
        s.returning = true;
        const double all = std::max<double>(1.0, returning_->accepted().turns);
        s.return_percent = int(std::min(100.0, returning_->turns_replayed() * 100.0 / all));
        return s;
    }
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
        s.lag.push_back(NetLagRow{l.slot, double(l.ms), false, false, 0.0});
        if (turn_host_ && !vote_ && l.ms >= cfg_.lag_drop_ms) s.can_drop = true;
    }
    for (const net::VoteCase& c : vote_cases()) {
        NetVoteRow r;
        r.player = int(c.accused);
        r.ms = double(c.lag_ms);
        r.in_favour = c.in_favour();
        r.needed = c.needed();
        r.open = c.open;
        r.can_vote = c.may_vote(start_.local_player);
        if (r.can_vote) {
            r.voted_drop = (c.drop >> start_.local_player & 1) != 0;
            r.voted_wait = (c.wait >> start_.local_player & 1) != 0;
            s.can_drop = s.can_drop || (c.open && !r.voted_drop);
        }
        s.votes.push_back(r);
    }
    for (const net::AwaySeat& a : away_rows_) {
        auto it = std::find_if(s.lag.begin(), s.lag.end(), [&](const NetLagRow& r) { return r.player == a.slot; });
        if (it == s.lag.end()) it = s.lag.insert(s.lag.end(), NetLagRow{a.slot, 0.0, false, false, 0.0});
        it->away = true;
        it->returning = a.returning;
        it->hold_ms = a.hold_ms;
    }
    const double quiet = now_ - host_heard_;
    if (!turn_host_ && quiet >= cfg_.lag_show_ms) {
        int host_player = -1;
        for (const int p : present_)
            if (p != start_.local_player && host_player < 0) host_player = p;
        s.lag.assign(1, NetLagRow{host_player, quiet, false, false, 0.0});
        s.votes.clear();
        s.can_drop = quiet >= cfg_.lag_drop_ms;
    }
    return s;
}

void NetSession::drop_lagging() {
    if (!match_live()) return;
    if (!turn_host_) {
        if (now_ - host_heard_ >= cfg_.lag_drop_ms) {
            host_gone();
            return;
        }
    }
    if (vote_ || !turn_host_) {
        for (const net::VoteCase& c : vote_cases())
            if (c.open) vote_drop(int(c.accused), true);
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
        if (turn_host_) {
            turn_host_->acknowledge(start_.local_player, a.turn, a.hash);
            if (keeper_) keeper_->turn_hashed(a.turn, a.hash);
        } else if (uplink_) uplink_->send(net::MsgType::TurnDone, net::encode_turn_done(net::TurnDone{a.turn, a.hash}));
    }
}

struct NetSession::ReturnTarget final : net::RejoinTarget {
    NetSession& s;
    NetGame& g;
    ReturnTarget(NetSession& session, NetGame& game) : s(session), g(game) {}
    bool apply(const net::Turn& t) override {
        if (!s.note_turn(t)) return false;
        s.NetSession::apply(g, t);
        return !s.lost_;
    }
    void tick() override { g.tick(); }
    std::uint64_t state_hash() override { return g.state_hash(); }
};

int NetSession::advance_return(NetGame& game) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point begin = Clock::now();
    ReturnTarget target(*this, game);
    int ran = 0;
    for (;;) {
        const int n = returning_->run(target, kReturnTicks);
        ran += n;
        if (n == 0 || game.decided()) break;
        if (std::chrono::duration<double, std::milli>(Clock::now() - begin).count() >= cfg_.return_budget_ms) break;
    }
    if (!lost_ && game.decided()) {
        decided_ = true;
        returning_.reset();
    }
    return ran;
}

int NetSession::advance(NetGame& game, double dt_ms) {
    if (match_live() && returning_) return advance_return(game);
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

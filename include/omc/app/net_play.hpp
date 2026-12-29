#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/session/race.hpp"
#include "omc/session/replay.hpp"
#include "omc/core/sha256.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

enum class NetStage : std::uint8_t { Idle, Joining, Lobby, Loading, Playing, Ended };
enum class NetSlotKind : std::uint8_t { Open, Closed, Human, Computer };
enum class NetMapState : std::uint8_t { Unknown, Missing, Different, Ready };
enum class NetExit : std::uint8_t { Surrendered, Left, Dropped };

struct NetGameRow {
    std::string address;
    std::uint16_t port = 0;
    std::string host_name;
    std::string map_name;
    int used = 0;
    int total = 0;
    bool same_build = false;
};

struct NetSlotRow {
    NetSlotKind kind = NetSlotKind::Open;
    std::string name;
    LobbyRace race = LobbyRace::Random;
    int team = -1;
    int difficulty = 0;
    int colour = -1;
    bool ready = false;
    NetMapState map = NetMapState::Unknown;
};

struct NetLobbyView {
    bool host = false;
    int slot = -1;
    std::string map_name;
    int speed = 0;
    int countdown = 0;
    int port = 0;
    std::vector<NetSlotRow> slots;
};

struct NetHostSetup {
    std::string map_name;
    core::Sha256Digest map_sha256{};
    int slots = 2;
    int speed = 4;
};

struct NetPlayer {
    std::string name;
    bool human = false;
    LobbyRace race = LobbyRace::Random;
    int team = -1;
    int difficulty = 0;
    int colour = -1;
};

struct NetStart {
    std::uint64_t seed = 0;
    std::string map_name;
    core::Sha256Digest map_sha256{};
    int speed = 4;
    int local_player = -1;
    std::int64_t start_time = 0;
    std::vector<NetPlayer> players;
};

struct NetLagRow {
    int player = -1;
    double ms = 0.0;
    bool away = false;
    bool returning = false;
    double hold_ms = 0.0;
};

struct NetVoteRow {
    int player = -1;
    double ms = 0.0;
    int in_favour = 0;
    int needed = 0;
    bool open = false;
    bool can_vote = false;
    bool voted_drop = false;
    bool voted_wait = false;
};

struct NetStatus {
    bool running = false;
    bool paused = false;
    bool desync = false;
    bool lost = false;
    bool decided = false;
    bool returning = false;
    int return_percent = 0;
    bool can_drop = false;
    int pause_player = -1;
    int pauses_used = 0;
    int pauses_max = 0;
    bool can_pause = false;
    bool can_resume = false;
    double resume_wait_ms = 0.0;
    std::vector<NetLagRow> lag;
    std::vector<NetVoteRow> votes;
};

struct NetReturnOffer {
    bool available = false;
    std::string address;
    std::string map_name;
};

class NetGame {
public:
    virtual ~NetGame() = default;
    virtual bool make(const std::string& id, std::int32_t player, sim::Unit& out) const = 0;
    virtual bool execute(std::int32_t player, const TimedOrder& t) = 0;
    virtual void tick() = 0;
    virtual void player_left(std::int32_t player, NetExit how) = 0;
    virtual bool decided() const = 0;
    virtual const sim::World& world() const = 0;
    virtual std::uint64_t state_hash() const = 0;
    virtual const OrderLog* orders() const { return nullptr; }
};

class NetPlay {
public:
    using MapLookup = std::function<bool(const std::string& name, const core::Sha256Digest& sha256)>;

    virtual ~NetPlay() = default;

    virtual void set_player_name(const std::string& name) = 0;
    virtual void pump(double now_ms) = 0;
    virtual NetStage stage() const = 0;
    virtual const std::string& message() const = 0;
    virtual void close() = 0;

    virtual bool browse(bool on) = 0;
    virtual std::vector<NetGameRow> games() const = 0;
    virtual bool host(const NetHostSetup& setup) = 0;
    virtual bool join(const std::string& address, std::uint16_t port) = 0;
    virtual NetReturnOffer return_offer() const { return {}; }
    virtual bool return_to_match() { return false; }
    virtual void forget_match() {}
    virtual void set_map_lookup(MapLookup lookup) = 0;

    virtual NetLobbyView lobby() const = 0;
    virtual const std::vector<std::string>& chat_lines() const = 0;
    virtual void set_race(int slot, LobbyRace race) = 0;
    virtual void set_team(int slot, int team) = 0;
    virtual void set_ready(bool ready) = 0;
    virtual void set_slot(int slot, NetSlotKind kind, int difficulty) = 0;
    virtual void kick(int slot) = 0;
    virtual void say(const std::string& text) = 0;
    virtual void start_match() = 0;
    virtual void cancel_start() = 0;

    virtual const NetStart& start() const = 0;
    virtual void set_progress(int percent) = 0;
    virtual void loaded(std::uint64_t data_hash) = 0;

    virtual NetStatus status() const = 0;
    virtual void send_order(const TimedOrder& t) = 0;
    virtual bool takes_orders() const { return true; }
    virtual void request_pause(bool on) = 0;
    virtual void surrender() = 0;
    virtual void leave() = 0;
    virtual void drop_lagging() = 0;
    virtual void vote_drop(int player, bool drop) { (void)player; (void)drop; }
    virtual int advance(NetGame& game, double dt_ms) = 0;
    virtual double tick_phase_ms() const = 0;
};

}

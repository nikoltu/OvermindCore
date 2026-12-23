#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/app/race.hpp"
#include "omc/app/session_identity.hpp"
#include "omc/net/wire.hpp"

namespace omc::net {

inline constexpr std::size_t kMaxLobbySlots = 8;
inline constexpr uint8_t kNoColour = 255;
inline constexpr uint8_t kNoSlot = 255;
inline constexpr std::size_t kMaxStoredChat = 64;
inline constexpr int32_t kMaxTurnTicks = 16;
inline constexpr uint32_t kMaxTurnIntervalUs = 2000000;

using SessionUid = std::array<uint8_t, 16>;

enum class SlotController : uint8_t { Open = 0, Closed = 1, Human = 2, Ai = 3 };
enum class MapStatus : uint8_t { Unknown = 0, Missing = 1, WrongHash = 2, Ready = 3 };

struct LobbySlot {
    std::string name;
    app::LobbyRace race = app::LobbyRace::Random;
    int8_t team = -1;
    uint8_t colour = kNoColour;
    SlotController controller = SlotController::Open;
    uint8_t difficulty = 0;
    bool ready = false;
    MapStatus map = MapStatus::Unknown;

    bool operator==(const LobbySlot& o) const;
};

struct TurnSettings {
    int32_t turn_ticks = 2;
    uint32_t turn_interval_us = 0;

    bool operator==(const TurnSettings& o) const {
        return turn_ticks == o.turn_ticks && turn_interval_us == o.turn_interval_us;
    }
};

struct LobbyState {
    uint32_t rev = 0;
    std::string map_name;
    core::Sha256Digest map_sha256{};
    uint8_t speed = 4;
    TurnSettings turn;
    std::vector<LobbySlot> slots;
    uint32_t observers = 0;

    bool operator==(const LobbyState& o) const;
};

struct SlotCount {
    uint8_t used = 0;
    uint8_t total = 0;
};
SlotCount count_slots(const LobbyState& s);

struct LobbySnapshot {
    uint8_t your_slot = kNoSlot;
    LobbyState state;
};

struct LobbyRequest {
    MsgType type = MsgType::SlotRequest;
    uint8_t slot = 0;
    SlotController controller = SlotController::Human;
    uint8_t difficulty = 0;
    uint8_t colour = kNoColour;
    app::LobbyRace race = app::LobbyRace::Random;
    int8_t team = -1;
    bool ready = false;

    static LobbyRequest take_slot(uint8_t slot, uint8_t colour = kNoColour);
    static LobbyRequest set_controller(uint8_t slot, SlotController c, uint8_t difficulty = 0,
                                       uint8_t colour = kNoColour);
    static LobbyRequest set_race(uint8_t slot, app::LobbyRace race);
    static LobbyRequest set_team(uint8_t slot, int8_t team);
    static LobbyRequest set_ready(uint8_t slot, bool ready);
};

enum class LobbyRefusal : uint8_t {
    None = 0,
    BadRequest = 1,
    NotYourSlot = 2,
    NotAllowed = 3,
    SlotNotOpen = 4,
    ColourTaken = 5,
    MapNotReady = 6,
    PlayersNotReady = 7,
    InProgress = 8,
    LobbyFull = 9,
    AlreadyJoined = 10,
    TooFast = 11,
    Kicked = 12,
    DataDiffers = 13,
};

struct RefuseMsg {
    MsgType request = MsgType::SlotRequest;
    LobbyRefusal reason = LobbyRefusal::None;
    bool closing = false;
};

struct MapReport {
    bool present = false;
    core::Sha256Digest sha256{};
};

struct ChatLine {
    uint8_t slot = 0;
    std::string text;
};

struct Countdown {
    uint32_t rev = 0;
    uint8_t seconds = 0;
};

struct StartMsg {
    uint64_t seed = 0;
    LobbyState lobby;
    uint64_t ruleset_hash = 0;
    int64_t start_time = 0;

    bool operator==(const StartMsg& o) const {
        return seed == o.seed && lobby == o.lobby && ruleset_hash == o.ruleset_hash && start_time == o.start_time;
    }
};

struct SlotProgress {
    uint8_t slot = 0;
    uint8_t percent = 0;
};

enum class StartStatus : uint8_t { Vacant = 0, Started = 1, NeverStarted = 2 };

std::vector<uint8_t> encode_join(const SessionUid& uid);
bool decode_join(const std::vector<uint8_t>& body, SessionUid& out);
std::vector<uint8_t> encode_snapshot(const LobbySnapshot& s);
bool decode_snapshot(const std::vector<uint8_t>& body, LobbySnapshot& out);
std::vector<uint8_t> encode_request(const LobbyRequest& q);
bool decode_request(MsgType type, const std::vector<uint8_t>& body, LobbyRequest& out);
std::vector<uint8_t> encode_refuse(const RefuseMsg& m);
bool decode_refuse(const std::vector<uint8_t>& body, RefuseMsg& out);
std::vector<uint8_t> encode_map_report(const MapReport& m);
bool decode_map_report(const std::vector<uint8_t>& body, MapReport& out);
std::vector<uint8_t> encode_chat(const ChatLine& c);
bool decode_chat(const std::vector<uint8_t>& body, ChatLine& out);
std::vector<uint8_t> encode_countdown(const Countdown& c);
bool decode_countdown(const std::vector<uint8_t>& body, Countdown& out);
std::vector<uint8_t> encode_start(const StartMsg& s);
bool decode_start(const std::vector<uint8_t>& body, StartMsg& out);
std::vector<uint8_t> encode_loading(const std::vector<SlotProgress>& p);
bool decode_loading(const std::vector<uint8_t>& body, std::vector<SlotProgress>& out);
std::vector<uint8_t> encode_loaded(uint64_t data_hash);
bool decode_loaded(const std::vector<uint8_t>& body, uint64_t& out);
std::vector<uint8_t> encode_go(const std::vector<StartStatus>& s);
bool decode_go(const std::vector<uint8_t>& body, std::vector<StartStatus>& out);

uint64_t start_seed(uint64_t host_seed, std::vector<SessionUid> uids);

enum class LobbyPhase : uint8_t { Joining, Lobby, Loading, Playing, Closed };

struct LobbyOut {
    int32_t peer = 0;
    Frame frame;
    bool last = false;
};

struct LobbyHostConfig {
    app::SessionIdentity identity;
    std::string player_name;
    SessionUid uid{};
    uint64_t host_seed = 0;
    std::string map_name;
    core::Sha256Digest map_sha256{};
    uint8_t speed = 4;
    TurnSettings turn;
    std::size_t slots = 2;
    uint8_t colours = 8;
    double countdown_ms = 3000.0;
    double loading_ms = 1000.0;
    double load_limit_ms = 120000.0;
    int32_t max_requests_per_s = 20;
    int32_t max_chat_per_s = 5;
    int32_t max_excess_per_s = 400;
};

class LobbyHost {
public:
    explicit LobbyHost(LobbyHostConfig cfg);

    bool receive(int32_t peer, const Frame& f);
    void disconnected(int32_t peer);
    void pump(double now_ms);
    std::vector<LobbyOut> take_out();

    LobbyRefusal request(const LobbyRequest& q);
    LobbyRefusal kick(uint8_t slot);
    LobbyRefusal set_map(const std::string& name, const core::Sha256Digest& sha256);
    LobbyRefusal set_speed(uint8_t speed);
    LobbyRefusal set_turn(const TurnSettings& turn);
    LobbyRefusal chat(const std::string& text);
    LobbyRefusal start(double now_ms, int64_t start_time);
    void cancel_start();
    void set_progress(uint8_t percent);
    void loaded(uint64_t data_hash);
    void close();

    LobbyPhase phase() const { return phase_; }
    const LobbyState& state() const { return state_; }
    uint8_t local_slot() const { return slot_; }
    bool counting_down() const { return counting_; }
    uint8_t countdown() const { return counting_ ? count_shown_ : uint8_t(0); }
    int32_t slot_of(int32_t peer) const;
    const StartMsg& start_message() const { return start_; }
    const std::vector<SlotProgress>& progress() const { return progress_; }
    const std::vector<StartStatus>& start_status() const { return status_; }
    const std::vector<uint8_t>& differing() const { return differing_; }
    std::vector<ChatLine> take_chat();

private:
    struct Peer {
        bool greeted = false;
        bool dropped = false;
        std::string name;
        SessionUid uid{};
        int32_t slot = -1;
        int32_t requests = 0;
        int32_t chats = 0;
        int32_t excess = 0;
    };

    bool allowed(Peer& p, int32_t& used, int32_t limit);
    void flush_state();
    void post(int32_t peer, MsgType type, std::vector<uint8_t> body, bool last = false);
    void post_all(MsgType type, const std::vector<uint8_t>& body, bool last = false);
    void refuse(int32_t peer, MsgType request, LobbyRefusal reason, bool closing = false);
    void drop(int32_t peer, MsgType request, LobbyRefusal reason);
    void vacate(Peer& p);
    void join(int32_t peer, Peer& p, const SessionUid& uid);
    LobbyRefusal apply(uint8_t actor, bool host, const LobbyRequest& q);
    LobbyRefusal apply_slot(uint8_t actor, bool host, const LobbyRequest& q);
    LobbyRefusal say(uint8_t slot, const std::string& text);
    void commit(const LobbyState& before);
    bool colour_free(uint8_t colour, std::size_t except) const;
    uint8_t first_free_colour() const;
    void begin_loading(double now_ms);
    void finish_loading();

    LobbyHostConfig cfg_;
    LobbyState state_;
    LobbyPhase phase_ = LobbyPhase::Lobby;
    uint8_t slot_ = 0;
    std::map<int32_t, Peer> peers_;
    std::vector<LobbyOut> out_;
    bool dirty_ = false;
    double window_start_ = 0.0;
    std::vector<SessionUid> kicked_;
    std::vector<ChatLine> chat_;
    bool counting_ = false;
    double count_end_ = 0.0;
    uint8_t count_shown_ = 0;
    int64_t start_time_ = 0;
    StartMsg start_;
    double load_begin_ = 0.0;
    double next_report_ = 0.0;
    std::vector<SlotProgress> progress_;
    std::vector<StartStatus> status_;
    std::vector<bool> loaded_;
    std::vector<uint64_t> data_hash_;
    std::vector<uint8_t> differing_;
    std::vector<bool> gone_;
};

struct LobbyClientConfig {
    app::SessionIdentity identity;
    std::string player_name;
    SessionUid uid{};
    double loading_ms = 1000.0;
};

class LobbyClient {
public:
    explicit LobbyClient(LobbyClientConfig cfg);

    bool receive(const Frame& f);
    void pump(double now_ms);
    std::vector<Frame> take_out();

    void request(const LobbyRequest& q);
    void report_map(const MapReport& m);
    void chat(const std::string& text);
    void set_progress(uint8_t percent) { percent_ = percent < 100 ? percent : uint8_t(100); }
    void loaded(uint64_t data_hash);
    void leave();

    LobbyPhase phase() const { return phase_; }
    const LobbyState& state() const { return state_; }
    uint8_t slot() const { return slot_; }
    uint8_t countdown() const { return countdown_; }
    const StartMsg& start_message() const { return start_; }
    const std::vector<SlotProgress>& progress() const { return progress_; }
    const std::vector<StartStatus>& start_status() const { return status_; }
    const std::vector<app::IdentityRefusal>& identity_refusals() const { return identity_refusals_; }
    const RefuseMsg& last_refusal() const { return refusal_; }
    std::vector<ChatLine> take_chat();
    const std::string& closed_reason() const { return closed_reason_; }

private:
    void post(MsgType type, std::vector<uint8_t> body);
    void shut(const std::string& reason, bool tell_host);
    bool handle(const Frame& f);

    LobbyClientConfig cfg_;
    LobbyPhase phase_ = LobbyPhase::Joining;
    LobbyState state_;
    uint8_t slot_ = kNoSlot;
    uint8_t countdown_ = 0;
    MapReport map_;
    StartMsg start_;
    uint8_t percent_ = 0;
    bool loaded_ = false;
    bool reported_ = false;
    double next_report_ = 0.0;
    std::vector<SlotProgress> progress_;
    std::vector<StartStatus> status_;
    std::vector<app::IdentityRefusal> identity_refusals_;
    RefuseMsg refusal_;
    std::vector<ChatLine> chat_;
    std::vector<Frame> out_;
    std::string closed_reason_;
};

}

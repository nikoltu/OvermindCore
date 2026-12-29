#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/session/replay.hpp"
#include "omc/session/session_identity.hpp"
#include "omc/net/turn_scheduler.hpp"

namespace omc::net {

inline constexpr uint16_t kDefaultGamePort = 6120;
inline constexpr std::size_t kFrameHeader = 5;
inline constexpr uint32_t kMaxFrameBody = 64 * 1024;

enum class MsgType : uint8_t {
    Hello = 1,
    Welcome = 2,
    Reject = 3,
    Ping = 4,
    Pong = 5,
    Leave = 27,
    Cmd = 40,
    TurnDone = 41,
    Desync = 42,
    DesyncDetail = 43,
    Lag = 44,
    TurnMsg = 45,
    LobbyJoin = 46,
    LobbySnapshot = 47,
    LobbyRefuse = 48,
    MapReport = 49,
    SlotRequest = 50,
    SetRace = 51,
    SetTeam = 52,
    Ready = 53,
    Chat = 54,
    Countdown = 55,
    Start = 56,
    Loading = 57,
    Loaded = 58,
    Go = 59,
    VoteCases = 60,
    VoteCast = 61,
};

struct Frame {
    MsgType type = MsgType::Ping;
    std::vector<uint8_t> body;
};

void encode_frame(MsgType type, const std::vector<uint8_t>& body, std::vector<uint8_t>& out);

class FrameDecoder {
public:
    bool feed(const uint8_t* data, std::size_t len, std::vector<Frame>& out);
    bool failed() const { return failed_; }

private:
    uint8_t header_[kFrameHeader] = {};
    std::size_t header_fill_ = 0;
    bool in_body_ = false;
    Frame cur_;
    std::size_t body_len_ = 0;
    bool failed_ = false;
};

struct Hello {
    app::SessionIdentity identity;
    std::string player_name;
};

struct Welcome {
    int32_t slot = -1;
    int32_t turn_ticks = 2;
    uint32_t turn_interval_us = 0;
    uint64_t seed = 1;
};

struct Ping {
    uint32_t nonce = 0;
    uint64_t time_us = 0;
};

struct TurnDone {
    uint32_t turn = 0;
    uint64_t hash = 0;
};

struct SlotLag {
    int32_t slot = -1;
    uint32_t ms = 0;
};
inline constexpr std::size_t kMaxLagEntries = 16;

std::vector<uint8_t> encode_hello(const Hello& h);
bool decode_hello(const std::vector<uint8_t>& body, Hello& out);
std::vector<uint8_t> encode_welcome(const Welcome& w);
bool decode_welcome(const std::vector<uint8_t>& body, Welcome& out);
std::vector<uint8_t> encode_reject(const std::vector<app::IdentityRefusal>& r);
bool decode_reject(const std::vector<uint8_t>& body, std::vector<app::IdentityRefusal>& out);
std::vector<uint8_t> encode_ping(const Ping& p);
bool decode_ping(const std::vector<uint8_t>& body, Ping& out);
std::vector<uint8_t> encode_command(const NetCommand& c);
bool decode_command(const std::vector<uint8_t>& body, int32_t slot, NetCommand& out);
std::vector<uint8_t> encode_turn(const Turn& t);
bool decode_turn(const std::vector<uint8_t>& body, Turn& out);
std::vector<uint8_t> encode_turn_done(const TurnDone& d);
bool decode_turn_done(const std::vector<uint8_t>& body, TurnDone& out);
std::vector<uint8_t> encode_lag(const std::vector<SlotLag>& lag);
bool decode_lag(const std::vector<uint8_t>& body, std::vector<SlotLag>& out);

using ProtoResolver = std::function<bool(const std::string& catalog_id, int32_t player, sim::Unit& out)>;

bool wire_order_fields_old();
bool wire_compact_old();
void encode_wire_order(const app::TimedOrder& t, std::vector<uint8_t>& out);
bool decode_wire_order(const uint8_t* data, std::size_t len, const ProtoResolver& resolve, app::TimedOrder& out);
bool command_proto_matches(const app::TimedOrder& received, const ProtoResolver& resolve);
bool wire_order_well_formed(const app::TimedOrder& t, int32_t slot);
bool order_owned(const sim::World& w, const app::TimedOrder& t, int32_t slot);

}

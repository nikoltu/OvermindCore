#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/session/session_identity.hpp"
#include "omc/net/turn_archive.hpp"
#include "omc/net/turn_scheduler.hpp"
#include "omc/net/wire.hpp"

namespace omc::net {

inline constexpr MsgType kMsgAwaySeats = MsgType(79);
inline constexpr MsgType kMsgRejoinTicket = MsgType(80);
inline constexpr MsgType kMsgRejoinAsk = MsgType(81);
inline constexpr MsgType kMsgRejoinRefuse = MsgType(82);
inline constexpr MsgType kMsgRejoinAccept = MsgType(83);
inline constexpr MsgType kMsgRejoinData = MsgType(84);
inline constexpr MsgType kMsgRejoinProgress = MsgType(85);
inline constexpr MsgType kMsgRejoinLive = MsgType(86);
inline constexpr MsgType kMsgRejoinCaughtUp = MsgType(87);
inline constexpr MsgType kMsgRejoinDone = MsgType(88);
inline constexpr MsgType kMsgRejoinAbort = MsgType(89);

using RejoinToken = std::array<uint8_t, 16>;

struct RejoinTicket {
    ArchiveKey game{};
    int32_t slot = -1;
    RejoinToken token{};
};

std::vector<uint8_t> encode_ticket(const RejoinTicket& t);
bool decode_ticket(const std::vector<uint8_t>& bytes, RejoinTicket& out);

struct AwaySeat {
    int32_t slot = -1;
    bool returning = false;
    uint32_t hold_ms = 0;
};

std::vector<uint8_t> encode_away(const std::vector<AwaySeat>& rows);
bool decode_away(const std::vector<uint8_t>& body, std::vector<AwaySeat>& out);

struct ReturnNote {
    RejoinTicket ticket;
    std::string address;
    uint16_t port = 0;
    std::string map_name;
    int64_t saved_at = 0;
};

std::vector<uint8_t> encode_return_note(const ReturnNote& n);
bool decode_return_note(const std::vector<uint8_t>& bytes, ReturnNote& out);

using RandomWord = std::function<uint32_t()>;

struct MatchKeys {
    ArchiveKey game{};
    std::map<int32_t, RejoinToken> tokens;

    static MatchKeys make(const std::vector<int32_t>& slots, const RandomWord& random = nullptr);
    RejoinTicket ticket(int32_t slot) const;
    bool admits(const RejoinTicket& t) const;
};

enum class RejoinRefusal : uint8_t {
    None = 0,
    BadRequest = 1,
    WrongGame = 2,
    BadToken = 3,
    SeatClosed = 4,
    IdentityDiffers = 5,
    Replaced = 6,
    TimedOut = 7,
    DataDiffers = 8,
    BadArchive = 9,
    ReplayDiffers = 10,
};
inline constexpr RejoinRefusal kLastRejoinRefusal = RejoinRefusal::ReplayDiffers;
const char* rejoin_refusal_text(RejoinRefusal r);

struct SeatState {
    int64_t last_ack = -1;
    uint32_t next_seq = 0;
};

struct RejoinAccept {
    int32_t slot = -1;
    SeatState seat;
    uint64_t data_hash = 0;
    uint32_t turns = 0;
    std::vector<uint8_t> start;
};

struct RejoinHostConfig {
    app::SessionIdentity identity;
    std::vector<uint8_t> start;
    uint64_t data_hash = 0;
    double stall_ms = 120000.0;
    double hash_wait_ms = 2000.0;
    uint32_t window_frames = 16;
    uint32_t frame_bytes = 16 * 1024;
};

struct RejoinOut {
    int32_t peer = 0;
    Frame frame;
    bool last = false;
};

enum class RejoinEventKind : uint8_t { Started, Returned, Failed };

struct RejoinEvent {
    RejoinEventKind kind = RejoinEventKind::Started;
    int32_t peer = 0;
    int32_t slot = -1;
    RejoinRefusal reason = RejoinRefusal::None;
};

class RejoinHost {
public:
    using SeatLookup = std::function<bool(int32_t slot, SeatState& out)>;

    RejoinHost(RejoinHostConfig cfg, MatchKeys keys, SeatLookup seats);

    const MatchKeys& keys() const { return keys_; }
    const TurnArchive& archive() const { return archive_; }

    void turn_released(const Turn& t);
    void turn_hashed(uint32_t turn, uint64_t hash);

    bool receive(int32_t peer, const Frame& f, double now_ms);
    void disconnected(int32_t peer);
    void close_seat(int32_t slot);
    void pump(double now_ms);
    bool serving(int32_t slot) const;
    bool serves_peer(int32_t peer) const { return sessions_.count(peer) != 0; }

    std::vector<RejoinOut> take_out();
    std::vector<RejoinEvent> take_events();

private:
    struct Session {
        int32_t slot = -1;
        std::size_t next_block = 0;
        bool tail_taken = false;
        std::vector<ArchiveBlock> tail;
        std::size_t next_tail = 0;
        core::Sha256Digest head{};
        uint32_t live_from = 0;
        std::vector<uint8_t> record;
        std::size_t record_at = 0;
        uint32_t sent = 0;
        uint32_t confirmed = 0;
        uint32_t replayed = 0;
        std::vector<Turn> waiting;
        bool live = false;
        bool caught_up = false;
        uint32_t claim_turns = 0;
        uint64_t claim_hash = 0;
        std::vector<TurnAck> recent;
        double claimed_at = 0.0;
        bool waited = false;
        bool returned = false;
        double moved = 0.0;
    };

    void ask(int32_t peer, const Frame& f, double now_ms);
    bool follow(Session& s, const Frame& f, double now_ms);
    void feed(int32_t peer, Session& s);
    bool next_record(Session& s);
    void settle();
    bool judge(const Session& s, bool& same) const;
    void refuse(int32_t peer, RejoinRefusal why, const std::vector<app::IdentityRefusal>& detail = {});
    void end_session(int32_t peer, RejoinRefusal why);
    void post(int32_t peer, MsgType type, std::vector<uint8_t> body, bool last = false);

    RejoinHostConfig cfg_;
    MatchKeys keys_;
    SeatLookup seats_;
    TurnArchive archive_;
    std::map<int32_t, Session> sessions_;
    std::vector<RejoinOut> out_;
    std::vector<RejoinEvent> events_;
};

class RejoinTarget {
public:
    virtual ~RejoinTarget() = default;
    virtual bool apply(const Turn& t) = 0;
    virtual void tick() = 0;
    virtual uint64_t state_hash() = 0;
};

enum class RejoinStage : uint8_t { Asking, Loading, Replaying, CaughtUp, Done, Failed };

class RejoinClient {
public:
    RejoinClient(const RejoinTicket& ticket, const Hello& hello);

    bool receive(const Frame& f);
    void loaded(uint64_t data_hash, const TurnConfig& cfg);
    int32_t run(RejoinTarget& game, int32_t max_ticks);
    std::vector<Frame> take_out();

    RejoinStage stage() const { return stage_; }
    RejoinRefusal reason() const { return reason_; }
    const std::string& detail() const { return detail_; }
    const std::vector<app::IdentityRefusal>& identity_refusals() const { return identity_; }
    const RejoinAccept& accepted() const { return accept_; }
    uint32_t turns_replayed() const { return replayed_; }
    uint64_t moves() const { return uint64_t(frames_) + next_turn_ + replayed_ + uint64_t(stage_); }
    void set_hash_stride(uint32_t turns) { stride_ = turns ? turns : 1; }

    std::vector<Turn> pending() const;
    TurnClient take_turns();
    std::vector<TurnAck> take_acks();

private:
    struct Packed {
        ArchiveBlock block;
        uint32_t frames = 0;
    };

    void take_data(const Frame& f);
    void take_live(const Frame& f);
    void fail(RejoinRefusal why, const std::string& detail, bool tell);
    void progress();
    void unpack();
    void check_caught_up();
    bool needs_hash(const ArchivedTurn& t) const;

    RejoinTicket ticket_;
    RejoinStage stage_ = RejoinStage::Asking;
    RejoinRefusal reason_ = RejoinRefusal::None;
    std::string detail_;
    std::vector<app::IdentityRefusal> identity_;
    RejoinAccept accept_;
    ArchiveReader reader_;
    std::vector<uint8_t> record_;
    uint32_t record_size_ = 0;
    uint32_t frames_ = 0;
    uint32_t confirmed_ = 0;
    uint32_t frames_reported_ = 0;
    std::deque<Packed> packed_;
    std::size_t packed_bytes_ = 0;
    std::deque<ArchivedTurn> queue_;
    std::deque<ArchivedTurn> later_;
    std::size_t queued_bytes_ = 0;
    uint32_t next_turn_ = 0;
    bool live_ = false;
    TurnConfig cfg_;
    TurnClient turns_{TurnConfig{}};
    std::vector<TurnAck> acks_;
    std::vector<TurnAck> recent_;
    uint32_t replayed_ = 0;
    uint32_t reported_ = 0;
    uint32_t stride_ = 16;
    uint64_t last_hash_ = 0;
    std::vector<Frame> out_;
};

}

#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <vector>

namespace omc::net {

enum class NetCommandKind : uint8_t { Game = 0, Pause = 1, Resume = 2, Surrender = 3, Leave = 4, Drop = 5 };
inline constexpr NetCommandKind kLastPeerCommand = NetCommandKind::Leave;
inline constexpr NetCommandKind kLastTurnCommand = NetCommandKind::Drop;

struct NetCommand {
    int32_t slot = 0;
    uint32_t seq = 0;
    NetCommandKind kind = NetCommandKind::Game;
    std::vector<uint8_t> bytes;
};

struct Turn {
    uint32_t n = 0;
    int32_t ticks = 0;
    std::vector<NetCommand> cmds;
};

struct TurnConfig {
    int32_t turn_ticks = 2;
    int32_t sync_limit = 10;
    int32_t max_commands_per_slot = 64;
    int32_t max_bytes_per_slot = 8 * 1024;
    int32_t max_turn_body = 48 * 1024;
    int32_t max_queued_per_slot = 1024;
    int32_t strikes_to_kick = 3;
    double turn_interval_ms = 0.0;
    double paused_turn_ms = 100.0;
    int32_t catch_up_above_ticks = 6;
    int32_t catch_up_until_ticks = 2;
    int32_t max_extra_ticks_per_frame = 2;
    int32_t max_ticks_per_frame = 8;
    int32_t max_pauses_per_slot = 0;
    double pause_hold_ms = 30000.0;

    static double interval_for(int32_t turn_ticks, double ticks_per_second);
};

struct DesyncGroup {
    uint64_t hash = 0;
    std::vector<int32_t> slots;
};

struct DesyncNotice {
    uint32_t turn = 0;
    std::vector<DesyncGroup> groups;
    std::vector<int32_t> minority;
};

struct PauseBook {
    bool paused = false;
    int32_t by = -1;
    double since = 0.0;
    std::map<int32_t, int32_t> used;

    int32_t count(int32_t slot) const;
    bool may_pause(int32_t slot, int32_t limit) const { return !paused && count(slot) < limit; }
    bool may_resume(int32_t slot, double now_ms, double hold_ms) const {
        return paused && (slot == by || now_ms - since >= hold_ms);
    }
    std::vector<uint8_t> rule(const NetCommand& c, double now_ms, int32_t limit, double hold_ms);
    bool follow(const NetCommand& c, double now_ms, int32_t limit);
};

enum class SubmitResult : uint8_t { Queued, Duplicate, Gap, Rejected, Kicked, Flood, NotPlaying };

class TurnHost {
public:
    using Validator = std::function<bool(const NetCommand&)>;

    TurnHost(TurnConfig cfg, std::vector<int32_t> playing_slots);

    void start(double now_ms);
    SubmitResult submit(const NetCommand& c);
    bool acknowledge(int32_t slot, uint32_t turn, uint64_t hash);
    void leave(int32_t slot);
    void drop(int32_t slot);
    void wait_for(int32_t slot, bool on);
    void resume_at(uint32_t turn, bool paused, int32_t slot, uint32_t next_seq);
    void restore_pauses(PauseBook book) { pauses_ = std::move(book); }
    bool waiting_for(int32_t slot) const;
    bool held_up_by(int32_t slot) const;
    int64_t last_ack(int32_t slot) const;
    uint32_t next_seq(int32_t slot) const;
    bool ending(int32_t slot) const;
    bool playing(int32_t slot) const;
    void install_validator(Validator v) { validator_ = std::move(v); }

    std::vector<Turn> poll(double now_ms);

    bool paused() const { return paused_; }
    uint32_t next_turn() const { return next_turn_; }
    double stalled_ms(double now_ms) const { return stalled_since_ < 0 ? 0.0 : now_ms - stalled_since_; }
    std::vector<int32_t> laggards() const;
    int32_t strikes(int32_t slot) const;
    bool kicked(int32_t slot) const;
    int64_t desync_turn() const { return desync_turn_; }
    const DesyncNotice& desync() const { return desync_; }
    bool desync_halted() const { return desync_halt_; }
    std::size_t queued() const { return incoming_.size(); }
    std::size_t pending_hash_turns() const { return hashes_.size(); }
    const TurnConfig& config() const { return cfg_; }

private:
    struct Slot {
        bool playing = true;
        bool kicked = false;
        int64_t ack = -1;
        uint32_t next_seq = 0;
        int32_t strikes = 0;
        int32_t queued = 0;
        bool gone = false;
        bool awaited = true;
    };
    void purge(int32_t slot);
    bool can_release(uint32_t n) const;
    Turn emit();
    void record_hash(int32_t slot, uint32_t turn, uint64_t hash);
    void compare_turn(uint32_t turn);
    void settle_hashes();
    void remove_slot(Slot& s);

    TurnConfig cfg_;
    std::map<int32_t, Slot> slots_;
    std::deque<NetCommand> incoming_;
    std::vector<NetCommand> injected_;
    Validator validator_;
    uint32_t next_turn_ = 0;
    double next_due_ = 0.0;
    double stalled_since_ = -1.0;
    bool started_ = false;
    bool paused_ = false;
    PauseBook pauses_;
    double clock_ms_ = 0.0;
    std::map<uint32_t, std::map<int32_t, uint64_t>> hashes_;
    int64_t desync_turn_ = -1;
    DesyncNotice desync_;
    bool desync_halt_ = false;
};

struct TurnAck {
    uint32_t turn = 0;
    uint64_t hash = 0;
};

class TurnClient {
public:
    explicit TurnClient(TurnConfig cfg) : cfg_(cfg) {}

    bool receive(Turn t);
    std::vector<Turn> take_due();
    bool can_step() const { return remaining_ > 0; }
    bool turn_ends() const { return remaining_ == 1; }
    uint32_t expected_turn() const { return expect_; }
    std::size_t queued_turns() const { return queue_.size(); }
    void stepped(uint64_t hash);
    std::vector<TurnAck> take_acks();

    int32_t frame_ticks(int32_t clock_ticks);
    int32_t backlog_ticks() const;
    bool behind() const { return behind_; }
    bool failed() const { return failed_; }
    uint32_t turns_applied() const { return applied_; }
    int64_t ticks_run() const { return ticks_run_; }
    int64_t ticks_granted() const { return ticks_granted_; }
    uint32_t current_turn() const { return current_; }

private:
    TurnConfig cfg_;
    std::deque<Turn> queue_;
    std::vector<TurnAck> acks_;
    uint32_t expect_ = 0;
    uint32_t current_ = 0;
    int32_t remaining_ = 0;
    bool in_turn_ = false;
    bool behind_ = false;
    bool failed_ = false;
    uint32_t applied_ = 0;
    int64_t ticks_run_ = 0;
    int64_t ticks_granted_ = 0;
    uint64_t last_hash_ = 0;
};

}

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/session/session_identity.hpp"
#include "omc/script/state.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

enum class ActionKind : uint8_t {
    None = 0,
    Gather = 1,
    GeyserBuild = 2,
    AssignBuilder = 3,
    CancelEffect = 4,
    CancelMorph = 5,
    SiegeDefender = 6,
    Deferred = 7,
    RootWalk = 8,
    Burrow = 9,
    Depot = 10,
    MorphSelection = 11,
    Salvage = 12,
    Merge = 13,
    ToggleCloak = 14,
    ToggleWeapon = 15,
    ToggleCreep = 16,
    Research = 17,
    WarpTrain = 18,
    LoadAll = 19,
    AddonNow = 20,
    LandAddon = 21,
    RelocateAddon = 22,
    Autocast = 23,
    CastTarget = 24,
    CastPoint = 25,
    CastInstant = 26,
    Unload = 27,
    CancelTrainSlot = 28,
    CancelEggs = 29,
    CancelChannel = 30,
    CancelTrain = 31,
    CancelConstruction = 32,
    LiftOff = 33,
    Land = 34,
    AutocastSet = 35,
    GatherNode = 36,
    ArmHangar = 37,
    Morph = 38,
    Cast = 39,
    ReturnCargo = 40,
    PlayerRule = 41,
};
inline constexpr uint8_t kActionKindLast = uint8_t(ActionKind::PlayerRule);

struct ClientAction {
    ActionKind kind = ActionKind::None;
    std::vector<uint32_t> units{};
    std::string abil{};
    std::string arg{};
    uint32_t target = sim::kNoTarget;
    uint32_t lead = sim::kNoTarget;
    sim::Fixed x{};
    sim::Fixed y{};
    int32_t page = 0;
    uint8_t flags = 0;
};

enum class ReplayPhase : uint8_t { AfterStep = 0, Input = 1, BeforeRules = 2, BeforeStep = 3 };
inline constexpr uint8_t kReplayPhaseLast = uint8_t(ReplayPhase::BeforeStep);

enum class NoteKind : uint8_t {
    None = 0,
    Bank = 1,
    GatherLink = 2,
    CastNow = 3,
    TierMorph = 4,
    ChargedBuild = 5,
    NovaLaunch = 6,
    Book = 7,
    BookAutocast = 8,
    MissionInput = 9,
    View = 10,
};
inline constexpr uint8_t kNoteKindLast = uint8_t(NoteKind::View);

enum class MissionInputKind : int32_t { None = 0, CinematicSkip = 1, Surrender = 2, DialogButton = 3, TransmissionSkip = 4, MenuChoice = 5, PortraitLoaded = 6, UnitClick = 7, UnitHighlight = 8, PlanetLaunch = 9, PlanetCancel = 10, DialogControl = 11, StoryPanel = 12, PlanetSelect = 13, PlanetContact = 14, PlanetReady = 15, AbortMission = 16, LoadDone = 17, Key = 18, Chat = 19, TipSeen = 20, CardButton = 21, MouseButton = 22, FilmOver = 23, HandOrder = 24, SaveGame = 25, Look = 26 };

struct MissionInput {
    MissionInputKind kind = MissionInputKind::None;
    uint32_t id = 0;
    int32_t value = 0;
    std::string text{};
};

struct ReplayNote {
    NoteKind kind = NoteKind::None;
    uint32_t unit = sim::kNoTarget;
    uint32_t target = sim::kNoTarget;
    uint32_t depot = sim::kNoTarget;
    bool gas = false;
    int32_t minerals = 0;
    int32_t vespene = 0;
    sim::Fixed x{};
    sim::Fixed y{};
    std::string unit_type{};
    std::string abil{};
};

inline constexpr int kMaxLogPlayer = 32;

struct TimedOrder {
    int tick = 0;
    uint32_t unit_id = 0;
    sim::Order order;
    bool queued = false;
    bool is_stop = false;
    bool is_command = false;
    sim::Command command;
    int32_t player = -1;
    bool is_action = false;
    ClientAction action;
    ReplayPhase phase = ReplayPhase::Input;
    ReplayNote note;
    std::string cast_abil;
    bool player_order = true;
    bool trigger_order = false;
    bool scripted = false;

    bool is_note() const { return note.kind != NoteKind::None; }
};

enum class RecordKind : uint8_t { Order, Stop, Command };
inline RecordKind record_kind(const TimedOrder& t) {
    if (t.is_command) return RecordKind::Command;
    return t.is_stop ? RecordKind::Stop : RecordKind::Order;
}

void overlay_recorded_unit(const sim::Unit& recorded, sim::Unit& base);
bool recorded_unit_equal(const sim::Unit& a, const sim::Unit& b);
void apply_timed_order(sim::World& w, const TimedOrder& t);
bool execute_timed_order(sim::World& w, const TimedOrder& t);

struct MissionSample {
    int32_t tick = 0;
    int32_t speed = 0;
    std::vector<uint32_t> selection;
};

struct AttachAnswer {
    uint32_t unit = 0;
    bool found = false;
    sim::Fixed x{}, y{}, z{};
};

struct LoadingNote {
    std::string image, title, subtitle, summary, text, help;
    int32_t scale = -1, anchor = 0, x = 0, y = 0, w = 0, h = 0;
};

struct MissionRecord {
    std::string campaign;
    std::string mission;
    bool campaign_active = false;
    bool script_speed = false;
    bool room_rules = false;
    std::vector<AttachAnswer> attach_answers;
    std::optional<LoadingNote> page;
    int32_t difficulty = 0;
    std::vector<std::pair<std::string, std::string>> banks;
    std::vector<MissionSample> samples;
    uint32_t unit_count = 0;
    bool has_script_hash = false;
    uint64_t script_hash = 0;
    uint32_t script_version = script::kFirstRunVersion;
    int32_t speed = 0;
    std::vector<uint32_t> selection;
    sim::Fixed view_x{};
    sim::Fixed view_y{};
};

struct SpeedChange {
    int32_t tick = 0;
    int32_t speed = 0;
};

struct OrderLog {
    uint32_t sim_revision = 0;
    uint64_t seed = 1;
    std::string map_id;
    std::vector<int32_t> player_races;
    std::vector<int32_t> player_teams;
    std::vector<int32_t> player_controllers;
    std::vector<int32_t> player_colours;
    std::vector<std::string> player_names;
    int32_t recorder_seat = -1;
    std::vector<SpeedChange> speeds;
    bool any_start_pair = false;
    std::vector<sim::Unit> initial_units;
    std::vector<TimedOrder> orders;
    int total_ticks = 0;
    bool has_session = false;
    SessionIdentity session;
    int32_t exact_from = -1;
    bool has_difficulty = false;
    int32_t ai_difficulty = 0;
    std::vector<int32_t> slot_difficulty;
    bool has_state_hash = false;
    uint64_t state_hash = 0;
    bool has_mission = false;
    MissionRecord mission;
    std::shared_ptr<const std::vector<uint8_t>> state;

    int32_t team_of(std::size_t p) const { return p < player_teams.size() ? player_teams[p] : -1; }
    int32_t controller_of(std::size_t p) const { return p < player_controllers.size() ? player_controllers[p] : (p == 0 ? 0 : 1); }
    int32_t colour_of(std::size_t p) const { return p < player_colours.size() ? player_colours[p] : -1; }
    bool has_colours() const {
        for (int32_t c : player_colours)
            if (c >= 0) return true;
        return false;
    }
    bool needs_v6_header() const {
        if (any_start_pair) return true;
        for (int32_t t : player_teams)
            if (t != -1) return true;
        for (std::size_t p = 0; p < player_controllers.size(); ++p)
            if (player_controllers[p] != (p == 0 ? 0 : 1)) return true;
        return false;
    }
    bool needs_v7_cost() const {
        for (const TimedOrder& t : orders)
            if (t.order.pay_due) return true;
        return false;
    }
    bool needs_v9_exact() const {
        if (exact_from >= 0 || has_difficulty || has_state_hash || has_mission) return true;
        for (const TimedOrder& t : orders)
            if (t.is_action || t.is_note() || t.phase != ReplayPhase::Input || !t.cast_abil.empty() ||
                !t.player_order || t.trigger_order || t.scripted ||
                (t.is_command && t.command.producer != sim::kNoTarget) || has_order_extras(t.order))
                return true;
        return false;
    }
    static bool has_order_extras(const sim::Order& o) {
        return o.exact_arrival || o.on_point || o.contact || o.walk_in || o.evict || o.approach_braked || o.phase != 0 ||
               o.phase_left.raw() != 0;
    }
};

struct ReplayTrace {
    std::vector<uint64_t> hashes;

    uint64_t final_hash() const { return hashes.empty() ? 0 : hashes.back(); }
    size_t size() const { return hashes.size(); }
    bool operator==(const ReplayTrace& o) const { return hashes == o.hashes; }
    bool operator!=(const ReplayTrace& o) const { return hashes != o.hashes; }
};

ReplayTrace replay(const OrderLog& log, const std::function<void(sim::World&)>& prepare = {});

class LogRecorder : public sim::OrderSink {
public:
    explicit LogRecorder(OrderLog& log) : log_(log) {}
    void on_order(int tick, uint32_t id, const sim::Order& o, bool queued) override {
        on_order_from(tick, id, o, queued, true, false);
    }
    void on_order_from(int tick, uint32_t id, const sim::Order& o, bool queued, bool player_order,
                       bool trigger_order) override {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.order = o;
        t.queued = queued;
        t.player_order = player_order;
        t.trigger_order = trigger_order;
        if (o.type == sim::OrderType::Cast && cast_namer_) t.cast_abil = cast_namer_(o.ability);
        add(std::move(t));
    }
    void on_stop(int tick, uint32_t id) override {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.is_stop = true;
        add(std::move(t));
    }
    void on_command(int tick, uint32_t id, const sim::Command& c) override { add_command(tick, id, c, false); }
    void on_queued_command(int tick, uint32_t id, const sim::Command& c) override { add_command(tick, id, c, true); }
    void add_command(int tick, uint32_t id, const sim::Command& c, bool queued) {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.is_command = true;
        t.queued = queued;
        t.command = c;
        add(std::move(t));
    }
    void on_morph(int tick, uint32_t id, const std::string& target) override {
        ReplayNote n;
        n.kind = NoteKind::TierMorph;
        n.unit = id;
        n.unit_type = target;
        add_note(tick, -1, std::move(n));
    }
    void add_action(int tick, int32_t player, const ClientAction& a) {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = a.units.empty() ? 0 : a.units.front();
        t.player = player;
        t.is_action = true;
        t.action = a;
        add(std::move(t));
    }
    void add_note(int tick, int32_t player, ReplayNote n) {
        TimedOrder t;
        t.tick = tick;
        t.player = player;
        t.note = std::move(n);
        add(std::move(t));
    }
    void add(TimedOrder t) {
        if (muted_ > 0) return;
        t.phase = phase_;
        t.scripted = scripted_;
        log_.orders.push_back(std::move(t));
    }
    void set_cast_namer(std::function<std::string(uint32_t)> f) { cast_namer_ = std::move(f); }
    void set_phase(ReplayPhase p) { phase_ = p; }
    bool muted() const { return muted_ > 0; }

    class Mute {
    public:
        explicit Mute(LogRecorder* r) : r_(r) {
            if (r_) ++r_->muted_;
        }
        ~Mute() {
            if (r_) --r_->muted_;
        }
        Mute(const Mute&) = delete;
        Mute& operator=(const Mute&) = delete;

    private:
        LogRecorder* r_;
    };

    class Script {
    public:
        Script(LogRecorder* r, ReplayPhase phase) : r_(r) {
            if (!r_) return;
            muted_ = std::exchange(r_->muted_, 0);
            phase_ = std::exchange(r_->phase_, phase);
            scripted_ = std::exchange(r_->scripted_, true);
        }
        ~Script() {
            if (!r_) return;
            r_->muted_ = muted_;
            r_->phase_ = phase_;
            r_->scripted_ = scripted_;
        }
        Script(const Script&) = delete;
        Script& operator=(const Script&) = delete;

    private:
        LogRecorder* r_;
        int muted_ = 0;
        ReplayPhase phase_ = ReplayPhase::Input;
        bool scripted_ = false;
    };

private:
    OrderLog& log_;
    bool scripted_ = false;
    ReplayPhase phase_ = ReplayPhase::Input;
    int muted_ = 0;
    std::function<std::string(uint32_t)> cast_namer_;
};

inline constexpr char kOrderLogMagic[8] = {'S', 'C', '2', 'R', 'L', 'O', 'G', '\0'};
inline constexpr uint32_t kOrderLogVersionParts = 11;
inline constexpr uint32_t kOrderLogVersionMission = 10;
inline constexpr uint32_t kOrderLogVersionExact = 9;
inline constexpr uint32_t kOrderLogVersionSession = 8;
inline constexpr uint32_t kOrderLogVersion = 7;
inline constexpr uint32_t kOrderLogVersionNoCost = 6;
inline constexpr uint32_t kOrderLogVersionTeamless = 5;

uint32_t order_log_write_version(const OrderLog& log);
void encode_timed_order(const TimedOrder& t, uint32_t version, std::vector<uint8_t>& out);
bool decode_timed_order(const uint8_t*& p, const uint8_t* end, uint32_t version, TimedOrder& out);
void write_order_log(const OrderLog& log, std::vector<uint8_t>& out);
enum class LogRead : uint8_t { Ok, CannotOpen, NotALog, NewerVersion, Damaged };
const char* log_read_text(LogRead r);
uint32_t replay_rules_revision(const OrderLog& log);
const char* replay_revision_warning(const OrderLog& log);
LogRead check_order_log(const uint8_t* data, size_t len, OrderLog& out);
LogRead check_order_log_file(const std::string& path, OrderLog& out);
LogRead check_order_log_head_file(const std::string& path, OrderLog& out);
bool read_order_log(const uint8_t* data, size_t len, OrderLog& out);
bool write_order_log_file(const OrderLog& log, const std::string& path);
bool read_order_log_file(const std::string& path, OrderLog& out);

}

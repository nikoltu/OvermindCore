#include "omc/net/lobby.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "byte_codec.hpp"
#include "omc/ai/difficulty.hpp"
#include "omc/app/game_clock.hpp"

namespace omc::net {

namespace {

constexpr std::size_t kNameLimit = 96;
constexpr std::size_t kMapNameLimit = 192;
constexpr std::size_t kChatLimit = 255;
constexpr uint8_t kSpeedLast = uint8_t(app::GameClock::Speed::Faster);
constexpr uint8_t kDifficultyLast = uint8_t(ai::Difficulty::Elite);
constexpr int8_t kTeamLast = int8_t(kMaxLobbySlots) - 1;

bool team_ok(int8_t t) { return t >= -1 && t <= kTeamLast; }

bool turn_ok(const TurnSettings& t) {
    return t.turn_ticks > 0 && t.turn_ticks <= kMaxTurnTicks && t.turn_interval_us <= kMaxTurnIntervalUs;
}

void store_chat(std::vector<ChatLine>& log, ChatLine line) {
    if (log.size() >= kMaxStoredChat) log.erase(log.begin());
    log.push_back(std::move(line));
}

SlotController get_controller(ByteReader& r) {
    const uint8_t v = r.u8();
    if (v > uint8_t(SlotController::Ai)) r.ok = false;
    return SlotController(v);
}

app::LobbyRace get_race(ByteReader& r) {
    const uint8_t v = r.u8();
    if (v > uint8_t(app::LobbyRace::Random)) r.ok = false;
    return app::LobbyRace(v);
}

int8_t get_team(ByteReader& r) {
    const int8_t v = int8_t(r.u8());
    if (!team_ok(v)) r.ok = false;
    return v;
}

uint8_t get_difficulty(ByteReader& r) {
    const uint8_t v = r.u8();
    if (v > kDifficultyLast) r.ok = false;
    return v;
}

void put_state(ByteWriter& w, const LobbyState& s) {
    w.u32(s.rev);
    w.text(s.map_name, kMapNameLimit);
    w.raw(s.map_sha256);
    w.u8(s.speed);
    w.u32(uint32_t(s.turn.turn_ticks));
    w.u32(s.turn.turn_interval_us);
    w.u32(s.observers);
    w.u8(uint8_t(s.slots.size()));
    for (const LobbySlot& x : s.slots) {
        w.text(x.name, kNameLimit);
        w.u8(uint8_t(x.race));
        w.u8(uint8_t(x.team));
        w.u8(x.colour);
        w.u8(uint8_t(x.controller));
        w.u8(x.difficulty);
        w.u8(x.ready ? 1 : 0);
        w.u8(uint8_t(x.map));
    }
}

void get_state(ByteReader& r, LobbyState& s) {
    s.rev = r.u32();
    s.map_name = r.text(kMapNameLimit);
    r.raw(s.map_sha256);
    s.speed = r.u8();
    s.turn.turn_ticks = int32_t(r.u32());
    s.turn.turn_interval_us = r.u32();
    s.observers = r.u32();
    const std::size_t n = r.u8();
    if (n == 0 || n > kMaxLobbySlots || s.speed > kSpeedLast || !turn_ok(s.turn)) r.ok = false;
    for (std::size_t i = 0; i < n && r.ok; ++i) {
        LobbySlot x;
        x.name = r.text(kNameLimit);
        x.race = get_race(r);
        x.team = get_team(r);
        x.colour = r.u8();
        x.controller = get_controller(r);
        x.difficulty = get_difficulty(r);
        x.ready = r.flag();
        const uint8_t map = r.u8();
        if (map > uint8_t(MapStatus::Ready)) r.ok = false;
        x.map = MapStatus(map);
        s.slots.push_back(std::move(x));
    }
}

template <class T, class F>
bool decode_with(const std::vector<uint8_t>& body, T& out, F read) {
    ByteReader r = reader_over(body);
    T v;
    read(r, v);
    if (!r.ok) return false;
    out = std::move(v);
    return true;
}

bool is_request(MsgType t) {
    return t == MsgType::SlotRequest || t == MsgType::SetRace || t == MsgType::SetTeam || t == MsgType::Ready;
}

}

bool LobbySlot::operator==(const LobbySlot& o) const {
    return name == o.name && race == o.race && team == o.team && colour == o.colour && controller == o.controller &&
           difficulty == o.difficulty && ready == o.ready && map == o.map;
}

bool LobbyState::operator==(const LobbyState& o) const {
    return rev == o.rev && map_name == o.map_name && map_sha256 == o.map_sha256 && speed == o.speed &&
           turn == o.turn && slots == o.slots && observers == o.observers;
}

SlotCount count_slots(const LobbyState& s) {
    SlotCount c;
    for (const LobbySlot& x : s.slots) {
        if (x.controller != SlotController::Closed) ++c.total;
        if (x.controller == SlotController::Human || x.controller == SlotController::Ai) ++c.used;
    }
    return c;
}

LobbyRequest LobbyRequest::take_slot(uint8_t slot, uint8_t colour) {
    return set_controller(slot, SlotController::Human, 0, colour);
}

LobbyRequest LobbyRequest::set_controller(uint8_t slot, SlotController c, uint8_t difficulty, uint8_t colour) {
    LobbyRequest q;
    q.slot = slot;
    q.controller = c;
    q.difficulty = difficulty;
    q.colour = colour;
    return q;
}

LobbyRequest LobbyRequest::set_race(uint8_t slot, app::LobbyRace race) {
    LobbyRequest q;
    q.type = MsgType::SetRace;
    q.slot = slot;
    q.race = race;
    return q;
}

LobbyRequest LobbyRequest::set_team(uint8_t slot, int8_t team) {
    LobbyRequest q;
    q.type = MsgType::SetTeam;
    q.slot = slot;
    q.team = team;
    return q;
}

LobbyRequest LobbyRequest::set_ready(uint8_t slot, bool ready) {
    LobbyRequest q;
    q.type = MsgType::Ready;
    q.slot = slot;
    q.ready = ready;
    return q;
}

std::vector<uint8_t> encode_join(const SessionUid& uid) { return std::vector<uint8_t>(uid.begin(), uid.end()); }

bool decode_join(const std::vector<uint8_t>& body, SessionUid& out) {
    return decode_with(body, out, [](ByteReader& r, SessionUid& u) { r.raw(u); });
}

std::vector<uint8_t> encode_snapshot(const LobbySnapshot& s) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(s.your_slot);
    put_state(w, s.state);
    return o;
}

bool decode_snapshot(const std::vector<uint8_t>& body, LobbySnapshot& out) {
    return decode_with(body, out, [](ByteReader& r, LobbySnapshot& s) {
        s.your_slot = r.u8();
        get_state(r, s.state);
        if (s.your_slot >= s.state.slots.size()) r.ok = false;
    });
}

std::vector<uint8_t> encode_request(const LobbyRequest& q) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(q.slot);
    if (q.type == MsgType::SlotRequest) {
        w.u8(uint8_t(q.controller));
        w.u8(q.difficulty);
        w.u8(q.colour);
    }
    if (q.type == MsgType::SetRace) w.u8(uint8_t(q.race));
    if (q.type == MsgType::SetTeam) w.u8(uint8_t(q.team));
    if (q.type == MsgType::Ready) w.u8(q.ready ? 1 : 0);
    return o;
}

bool decode_request(MsgType type, const std::vector<uint8_t>& body, LobbyRequest& out) {
    if (!is_request(type)) return false;
    return decode_with(body, out, [type](ByteReader& r, LobbyRequest& q) {
        q.type = type;
        q.slot = r.u8();
        if (type == MsgType::SlotRequest) {
            q.controller = get_controller(r);
            q.difficulty = get_difficulty(r);
            q.colour = r.u8();
        }
        if (type == MsgType::SetRace) q.race = get_race(r);
        if (type == MsgType::SetTeam) q.team = get_team(r);
        if (type == MsgType::Ready) q.ready = r.flag();
    });
}

std::vector<uint8_t> encode_refuse(const RefuseMsg& m) {
    return {uint8_t(m.request), uint8_t(m.reason), uint8_t(m.closing ? 1 : 0)};
}

bool decode_refuse(const std::vector<uint8_t>& body, RefuseMsg& out) {
    return decode_with(body, out, [](ByteReader& r, RefuseMsg& m) {
        m.request = MsgType(r.u8());
        const uint8_t reason = r.u8();
        if (reason > uint8_t(LobbyRefusal::DataDiffers)) r.ok = false;
        m.reason = LobbyRefusal(reason);
        m.closing = r.flag();
    });
}

std::vector<uint8_t> encode_map_report(const MapReport& m) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(m.present ? 1 : 0);
    w.raw(m.sha256);
    return o;
}

bool decode_map_report(const std::vector<uint8_t>& body, MapReport& out) {
    return decode_with(body, out, [](ByteReader& r, MapReport& m) {
        m.present = r.flag();
        r.raw(m.sha256);
    });
}

std::vector<uint8_t> encode_chat(const ChatLine& c) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(c.slot);
    w.text(c.text, kChatLimit);
    return o;
}

bool decode_chat(const std::vector<uint8_t>& body, ChatLine& out) {
    return decode_with(body, out, [](ByteReader& r, ChatLine& c) {
        c.slot = r.u8();
        c.text = r.text(kChatLimit);
    });
}

std::vector<uint8_t> encode_countdown(const Countdown& c) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(c.rev);
    w.u8(c.seconds);
    return o;
}

bool decode_countdown(const std::vector<uint8_t>& body, Countdown& out) {
    return decode_with(body, out, [](ByteReader& r, Countdown& c) {
        c.rev = r.u32();
        c.seconds = r.u8();
    });
}

std::vector<uint8_t> encode_start(const StartMsg& s) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u64(s.seed);
    put_state(w, s.lobby);
    w.u64(s.ruleset_hash);
    w.u64(uint64_t(s.start_time));
    return o;
}

bool decode_start(const std::vector<uint8_t>& body, StartMsg& out) {
    return decode_with(body, out, [](ByteReader& r, StartMsg& s) {
        s.seed = r.u64();
        get_state(r, s.lobby);
        s.ruleset_hash = r.u64();
        s.start_time = int64_t(r.u64());
    });
}

std::vector<uint8_t> encode_loading(const std::vector<SlotProgress>& p) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(uint8_t(p.size()));
    for (const SlotProgress& x : p) {
        w.u8(x.slot);
        w.u8(x.percent);
    }
    return o;
}

bool decode_loading(const std::vector<uint8_t>& body, std::vector<SlotProgress>& out) {
    return decode_with(body, out, [](ByteReader& r, std::vector<SlotProgress>& p) {
        const std::size_t n = r.u8();
        if (n > kMaxLobbySlots) r.ok = false;
        for (std::size_t i = 0; i < n && r.ok; ++i) {
            SlotProgress x;
            x.slot = r.u8();
            x.percent = r.u8();
            if (x.slot >= kMaxLobbySlots || x.percent > 100) r.ok = false;
            p.push_back(x);
        }
    });
}

std::vector<uint8_t> encode_loaded(uint64_t data_hash) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u64(data_hash);
    return o;
}

bool decode_loaded(const std::vector<uint8_t>& body, uint64_t& out) {
    return decode_with(body, out, [](ByteReader& r, uint64_t& h) { h = r.u64(); });
}

std::vector<uint8_t> encode_go(const std::vector<StartStatus>& s) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(uint8_t(s.size()));
    for (const StartStatus x : s) w.u8(uint8_t(x));
    return o;
}

bool decode_go(const std::vector<uint8_t>& body, std::vector<StartStatus>& out) {
    return decode_with(body, out, [](ByteReader& r, std::vector<StartStatus>& s) {
        const std::size_t n = r.u8();
        if (n > kMaxLobbySlots) r.ok = false;
        for (std::size_t i = 0; i < n && r.ok; ++i) {
            const uint8_t v = r.u8();
            if (v > uint8_t(StartStatus::NeverStarted)) r.ok = false;
            s.push_back(StartStatus(v));
        }
    });
}

uint64_t start_seed(uint64_t host_seed, std::vector<SessionUid> uids) {
    std::sort(uids.begin(), uids.end());
    core::Sha256 h;
    for (const SessionUid& u : uids) h.update(u.data(), u.size());
    const core::Sha256Digest d = h.finish();
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= uint64_t(d[std::size_t(i)]) << (8 * i);
    return host_seed ^ v;
}

LobbyHost::LobbyHost(LobbyHostConfig cfg) : cfg_(std::move(cfg)) {
    state_.rev = 1;
    state_.map_name = clean_text(cfg_.map_name, kMapNameLimit);
    state_.map_sha256 = cfg_.map_sha256;
    state_.speed = std::min(cfg_.speed, kSpeedLast);
    if (turn_ok(cfg_.turn)) state_.turn = cfg_.turn;
    state_.slots.resize(std::max<std::size_t>(1, std::min(cfg_.slots, kMaxLobbySlots)));
    cfg_.colours = std::max<uint8_t>(uint8_t(kMaxLobbySlots), std::min<uint8_t>(cfg_.colours, kNoColour - 1));
    LobbySlot& me = state_.slots[0];
    me.name = clean_text(cfg_.player_name, kNameLimit);
    me.controller = SlotController::Human;
    me.colour = 0;
    me.map = MapStatus::Ready;
}

void LobbyHost::post(int32_t peer, MsgType type, std::vector<uint8_t> body, bool last) {
    out_.push_back(LobbyOut{peer, Frame{type, std::move(body)}, last});
}

void LobbyHost::post_all(MsgType type, const std::vector<uint8_t>& body, bool last) {
    for (const auto& [id, p] : peers_)
        if (p.slot >= 0 && !p.dropped) post(id, type, body, last);
}

void LobbyHost::refuse(int32_t peer, MsgType request, LobbyRefusal reason, bool closing) {
    post(peer, MsgType::LobbyRefuse, encode_refuse(RefuseMsg{request, reason, closing}), closing);
}

void LobbyHost::drop(int32_t peer, MsgType request, LobbyRefusal reason) {
    Peer& p = peers_[peer];
    refuse(peer, request, reason, true);
    p.dropped = true;
    vacate(p);
}

void LobbyHost::commit(const LobbyState& before) {
    if (state_ == before) return;
    ++state_.rev;
    counting_ = false;
    dirty_ = true;
}

void LobbyHost::flush_state() {
    if (!dirty_) return;
    dirty_ = false;
    for (const auto& [id, p] : peers_)
        if (p.slot >= 0 && !p.dropped)
            post(id, MsgType::LobbySnapshot, encode_snapshot(LobbySnapshot{uint8_t(p.slot), state_}));
}

bool LobbyHost::allowed(Peer& p, int32_t& used, int32_t limit) {
    if (used < limit) {
        ++used;
        return true;
    }
    ++p.excess;
    return false;
}

bool LobbyHost::colour_free(uint8_t colour, std::size_t except) const {
    for (std::size_t i = 0; i < state_.slots.size(); ++i)
        if (i != except && state_.slots[i].colour == colour) return false;
    return true;
}

uint8_t LobbyHost::first_free_colour() const {
    uint8_t c = 0;
    while (!colour_free(c, state_.slots.size())) ++c;
    return c;
}

int32_t LobbyHost::slot_of(int32_t peer) const {
    const auto it = peers_.find(peer);
    return it == peers_.end() ? -1 : it->second.slot;
}

void LobbyHost::vacate(Peer& p) {
    if (p.slot < 0) return;
    const std::size_t slot = std::size_t(p.slot);
    p.slot = -1;
    if (phase_ == LobbyPhase::Lobby) {
        const LobbyState before = state_;
        state_.slots[slot] = LobbySlot{};
        commit(before);
    } else if (phase_ == LobbyPhase::Loading) {
        gone_[slot] = true;
    }
}

void LobbyHost::join(int32_t peer, Peer& p, const SessionUid& uid) {
    if (phase_ != LobbyPhase::Lobby) return drop(peer, MsgType::LobbyJoin, LobbyRefusal::InProgress);
    bool known = uid == cfg_.uid;
    for (const auto& [id, other] : peers_) known = known || (other.slot >= 0 && other.uid == uid);
    if (known) return drop(peer, MsgType::LobbyJoin, LobbyRefusal::AlreadyJoined);
    if (std::find(kicked_.begin(), kicked_.end(), uid) != kicked_.end())
        return drop(peer, MsgType::LobbyJoin, LobbyRefusal::Kicked);
    if (counting_) return drop(peer, MsgType::LobbyJoin, LobbyRefusal::InProgress);
    const auto open = std::find_if(state_.slots.begin(), state_.slots.end(),
                                   [](const LobbySlot& s) { return s.controller == SlotController::Open; });
    if (open == state_.slots.end()) return drop(peer, MsgType::LobbyJoin, LobbyRefusal::LobbyFull);
    const LobbyState before = state_;
    LobbySlot s;
    s.name = p.name;
    s.controller = SlotController::Human;
    s.colour = first_free_colour();
    *open = std::move(s);
    p.uid = uid;
    p.slot = int32_t(open - state_.slots.begin());
    Welcome w;
    w.slot = p.slot;
    w.turn_ticks = state_.turn.turn_ticks;
    w.turn_interval_us = state_.turn.turn_interval_us;
    w.seed = 0;
    post(peer, MsgType::Welcome, encode_welcome(w));
    commit(before);
}

LobbyRefusal LobbyHost::apply_slot(uint8_t actor, bool host, const LobbyRequest& q) {
    LobbySlot& target = state_.slots[q.slot];
    const bool own = q.slot == actor;
    if (own && q.controller != SlotController::Human) return LobbyRefusal::NotAllowed;
    if (!own && target.controller == SlotController::Human) return LobbyRefusal::NotYourSlot;
    if (q.controller != SlotController::Human && !host) return LobbyRefusal::NotAllowed;
    if (q.colour != kNoColour) {
        const bool vacant = q.controller == SlotController::Open || q.controller == SlotController::Closed;
        if (q.colour >= cfg_.colours || vacant) return LobbyRefusal::BadRequest;
        const std::size_t holder = q.controller == SlotController::Human ? actor : q.slot;
        if (!colour_free(q.colour, holder)) return LobbyRefusal::ColourTaken;
    }
    if (q.controller == SlotController::Human) {
        if (!own) {
            if (target.controller != SlotController::Open) return LobbyRefusal::SlotNotOpen;
            std::swap(target, state_.slots[actor]);
            target.ready = false;
            if (host) slot_ = q.slot;
            for (auto& [id, p] : peers_)
                if (!host && p.slot == actor) p.slot = q.slot;
        }
        if (q.colour != kNoColour) target.colour = q.colour;
        return LobbyRefusal::None;
    }
    if (q.controller != SlotController::Ai) {
        target = LobbySlot{};
        target.controller = q.controller;
        return LobbyRefusal::None;
    }
    if (q.difficulty == 0 || q.difficulty > kDifficultyLast) return LobbyRefusal::BadRequest;
    if (target.controller != SlotController::Ai) {
        target = LobbySlot{};
        target.controller = SlotController::Ai;
        target.colour = q.colour == kNoColour ? first_free_colour() : q.colour;
        target.ready = true;
        target.map = MapStatus::Ready;
    }
    target.difficulty = q.difficulty;
    if (q.colour != kNoColour) target.colour = q.colour;
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::apply(uint8_t actor, bool host, const LobbyRequest& q) {
    if (phase_ != LobbyPhase::Lobby || (counting_ && !host)) return LobbyRefusal::InProgress;
    if (q.slot >= state_.slots.size() || !is_request(q.type)) return LobbyRefusal::BadRequest;
    const LobbyState before = state_;
    LobbySlot& target = state_.slots[q.slot];
    if (q.type == MsgType::SlotRequest) {
        const LobbyRefusal r = apply_slot(actor, host, q);
        if (r == LobbyRefusal::None) commit(before);
        return r;
    }
    if (q.slot != actor) {
        if (target.controller == SlotController::Human) return LobbyRefusal::NotYourSlot;
        if (!host || target.controller != SlotController::Ai || q.type == MsgType::Ready)
            return LobbyRefusal::NotAllowed;
    }
    if (q.type == MsgType::SetRace) {
        if (uint8_t(q.race) > uint8_t(app::LobbyRace::Random)) return LobbyRefusal::BadRequest;
        target.race = q.race;
    } else if (q.type == MsgType::SetTeam) {
        if (!team_ok(q.team)) return LobbyRefusal::BadRequest;
        target.team = q.team;
    } else {
        if (q.ready && target.map != MapStatus::Ready) return LobbyRefusal::MapNotReady;
        target.ready = q.ready;
    }
    commit(before);
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::request(const LobbyRequest& q) { return apply(slot_, true, q); }

LobbyRefusal LobbyHost::kick(uint8_t slot) {
    if (phase_ != LobbyPhase::Lobby && phase_ != LobbyPhase::Loading) return LobbyRefusal::InProgress;
    if (slot >= state_.slots.size()) return LobbyRefusal::BadRequest;
    if (slot == slot_) return LobbyRefusal::NotAllowed;
    for (auto& [id, p] : peers_) {
        if (p.dropped || p.slot != int32_t(slot)) continue;
        if (kicked_.size() >= 256) kicked_.erase(kicked_.begin());
        kicked_.push_back(p.uid);
        drop(id, MsgType::LobbyJoin, LobbyRefusal::Kicked);
        return LobbyRefusal::None;
    }
    return LobbyRefusal::NotAllowed;
}

LobbyRefusal LobbyHost::set_map(const std::string& name, const core::Sha256Digest& sha256) {
    if (phase_ != LobbyPhase::Lobby) return LobbyRefusal::InProgress;
    const LobbyState before = state_;
    state_.map_name = clean_text(name, kMapNameLimit);
    if (state_.map_sha256 != sha256) {
        state_.map_sha256 = sha256;
        for (std::size_t i = 0; i < state_.slots.size(); ++i) {
            LobbySlot& s = state_.slots[i];
            if (s.controller != SlotController::Human) continue;
            s.ready = false;
            if (i != slot_) s.map = MapStatus::Unknown;
        }
    }
    commit(before);
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::set_speed(uint8_t speed) {
    if (phase_ != LobbyPhase::Lobby) return LobbyRefusal::InProgress;
    if (speed > kSpeedLast) return LobbyRefusal::BadRequest;
    const LobbyState before = state_;
    state_.speed = speed;
    commit(before);
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::set_turn(const TurnSettings& turn) {
    if (phase_ != LobbyPhase::Lobby) return LobbyRefusal::InProgress;
    if (!turn_ok(turn)) return LobbyRefusal::BadRequest;
    const LobbyState before = state_;
    state_.turn = turn;
    commit(before);
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::say(uint8_t slot, const std::string& text) {
    if (phase_ != LobbyPhase::Lobby && phase_ != LobbyPhase::Loading) return LobbyRefusal::InProgress;
    const ChatLine line{slot, clean_text(text, kChatLimit)};
    if (line.text.empty()) return LobbyRefusal::BadRequest;
    store_chat(chat_, line);
    post_all(MsgType::Chat, encode_chat(line));
    return LobbyRefusal::None;
}

LobbyRefusal LobbyHost::chat(const std::string& text) { return say(slot_, text); }

LobbyRefusal LobbyHost::start(double now_ms, int64_t start_time) {
    if (phase_ != LobbyPhase::Lobby || counting_) return LobbyRefusal::InProgress;
    for (std::size_t i = 0; i < state_.slots.size(); ++i) {
        const LobbySlot& s = state_.slots[i];
        if (i != slot_ && s.controller == SlotController::Human && (!s.ready || s.map != MapStatus::Ready))
            return LobbyRefusal::PlayersNotReady;
    }
    counting_ = true;
    count_end_ = now_ms + cfg_.countdown_ms;
    count_shown_ = 0;
    start_time_ = start_time;
    pump(now_ms);
    return LobbyRefusal::None;
}

void LobbyHost::cancel_start() {
    if (!counting_) return;
    counting_ = false;
    post_all(MsgType::Countdown, encode_countdown(Countdown{state_.rev, 0}));
}

void LobbyHost::begin_loading(double now_ms) {
    flush_state();
    counting_ = false;
    phase_ = LobbyPhase::Loading;
    std::vector<SessionUid> uids{cfg_.uid};
    for (const auto& [id, p] : peers_)
        if (p.slot >= 0) uids.push_back(p.uid);
    start_.seed = start_seed(cfg_.host_seed, std::move(uids));
    start_.lobby = state_;
    start_.ruleset_hash = cfg_.identity.ruleset_hash;
    start_.start_time = start_time_;
    load_begin_ = now_ms;
    next_report_ = now_ms + cfg_.loading_ms;
    loaded_.assign(state_.slots.size(), false);
    data_hash_.assign(state_.slots.size(), 0);
    differing_.clear();
    gone_.assign(state_.slots.size(), false);
    progress_.clear();
    for (std::size_t i = 0; i < state_.slots.size(); ++i)
        if (state_.slots[i].controller == SlotController::Human) progress_.push_back(SlotProgress{uint8_t(i), 0});
    post_all(MsgType::Start, encode_start(start_));
}

void LobbyHost::finish_loading() {
    for (std::size_t i = 0; i < state_.slots.size() && loaded_[slot_]; ++i)
        if (loaded_[i] && !gone_[i] && data_hash_[i] != data_hash_[slot_]) differing_.push_back(uint8_t(i));
    if (!differing_.empty()) {
        phase_ = LobbyPhase::Closed;
        for (auto& [id, p] : peers_)
            if (p.slot >= 0) drop(id, MsgType::Loaded, LobbyRefusal::DataDiffers);
        return;
    }
    status_.assign(state_.slots.size(), StartStatus::Vacant);
    for (std::size_t i = 0; i < state_.slots.size(); ++i) {
        const SlotController c = state_.slots[i].controller;
        if (c == SlotController::Ai) status_[i] = StartStatus::Started;
        if (c == SlotController::Human)
            status_[i] = loaded_[i] && !gone_[i] ? StartStatus::Started : StartStatus::NeverStarted;
    }
    phase_ = LobbyPhase::Playing;
    post_all(MsgType::Go, encode_go(status_));
}

void LobbyHost::pump(double now_ms) {
    if (now_ms - window_start_ >= 1000.0 || now_ms < window_start_) {
        window_start_ = now_ms;
        for (auto& [id, p] : peers_) p.requests = p.chats = p.excess = 0;
    }
    flush_state();
    if (counting_) {
        const double left = count_end_ - now_ms;
        if (left <= 0.0) {
            begin_loading(now_ms);
            return;
        }
        const uint8_t seconds = uint8_t(std::min(255.0, std::ceil(left / 1000.0)));
        if (seconds != count_shown_) {
            count_shown_ = seconds;
            post_all(MsgType::Countdown, encode_countdown(Countdown{state_.rev, seconds}));
        }
        return;
    }
    if (phase_ != LobbyPhase::Loading) return;
    bool waiting = false;
    for (const SlotProgress& p : progress_) waiting = waiting || (!loaded_[p.slot] && !gone_[p.slot]);
    if (!waiting || now_ms - load_begin_ >= cfg_.load_limit_ms) {
        finish_loading();
        return;
    }
    if (now_ms < next_report_) return;
    next_report_ = now_ms + cfg_.loading_ms;
    post_all(MsgType::Loading, encode_loading(progress_));
}

void LobbyHost::set_progress(uint8_t percent) {
    for (SlotProgress& p : progress_)
        if (p.slot == slot_ && !loaded_[p.slot]) p.percent = std::min<uint8_t>(percent, 100);
}

void LobbyHost::loaded(uint64_t data_hash) {
    if (phase_ != LobbyPhase::Loading) return;
    data_hash_[slot_] = data_hash;
    set_progress(100);
    loaded_[slot_] = true;
}

void LobbyHost::close() {
    if (phase_ == LobbyPhase::Closed) return;
    counting_ = false;
    phase_ = LobbyPhase::Closed;
    post_all(MsgType::Leave, {}, true);
}

void LobbyHost::disconnected(int32_t peer) {
    const auto it = peers_.find(peer);
    if (it == peers_.end()) return;
    vacate(it->second);
    peers_.erase(it);
}

bool LobbyHost::receive(int32_t peer, const Frame& f) {
    Peer& p = peers_[peer];
    if (p.dropped) return true;
    if (phase_ == LobbyPhase::Closed) {
        drop(peer, f.type, LobbyRefusal::InProgress);
        return true;
    }
    if (p.slot < 0) {
        Hello h;
        SessionUid uid{};
        if (!p.greeted && f.type == MsgType::Hello && decode_hello(f.body, h)) {
            const std::vector<app::IdentityRefusal> bad =
                app::compare_session_identity(cfg_.identity, h.identity, false);
            if (!bad.empty()) {
                post(peer, MsgType::Reject, encode_reject(bad), true);
                p.dropped = true;
                return true;
            }
            p.greeted = true;
            p.name = clean_text(h.player_name, kNameLimit);
        } else if (p.greeted && f.type == MsgType::LobbyJoin && decode_join(f.body, uid)) {
            join(peer, p, uid);
        } else {
            drop(peer, f.type, LobbyRefusal::BadRequest);
        }
        return true;
    }
    const uint8_t slot = uint8_t(p.slot);
    if (phase_ == LobbyPhase::Playing) return f.type == MsgType::Loaded || f.type == MsgType::Loading;
    if (f.type == MsgType::Leave) {
        p.dropped = true;
        vacate(p);
        return true;
    }
    const bool limited = is_request(f.type) || f.type == MsgType::MapReport;
    if ((limited && !allowed(p, p.requests, cfg_.max_requests_per_s)) ||
        (f.type == MsgType::Chat && !allowed(p, p.chats, cfg_.max_chat_per_s))) {
        if (p.excess > cfg_.max_excess_per_s) drop(peer, f.type, LobbyRefusal::TooFast);
        return true;
    }
    LobbyRefusal result = LobbyRefusal::None;
    if (is_request(f.type)) {
        LobbyRequest q;
        if (!decode_request(f.type, f.body, q)) {
            drop(peer, f.type, LobbyRefusal::BadRequest);
            return true;
        }
        result = apply(slot, false, q);
    } else if (f.type == MsgType::Chat) {
        ChatLine c;
        if (!decode_chat(f.body, c)) {
            drop(peer, f.type, LobbyRefusal::BadRequest);
            return true;
        }
        result = c.slot == slot ? say(slot, c.text) : LobbyRefusal::NotYourSlot;
    } else if (f.type == MsgType::MapReport) {
        MapReport m;
        if (!decode_map_report(f.body, m)) {
            drop(peer, f.type, LobbyRefusal::BadRequest);
            return true;
        }
        if (phase_ != LobbyPhase::Lobby || counting_) return true;
        const LobbyState before = state_;
        LobbySlot& s = state_.slots[slot];
        s.map = !m.present ? MapStatus::Missing
                : m.sha256 == state_.map_sha256 ? MapStatus::Ready : MapStatus::WrongHash;
        if (s.map != MapStatus::Ready) s.ready = false;
        commit(before);
    } else if (phase_ == LobbyPhase::Loading && f.type == MsgType::Loading) {
        std::vector<SlotProgress> in;
        if (!decode_loading(f.body, in)) {
            drop(peer, f.type, LobbyRefusal::BadRequest);
            return true;
        }
        for (const SlotProgress& x : in)
            for (SlotProgress& mine : progress_)
                if (x.slot == slot && mine.slot == slot && !loaded_[slot]) mine.percent = x.percent;
    } else if (phase_ == LobbyPhase::Loading && f.type == MsgType::Loaded) {
        uint64_t hash = 0;
        if (!decode_loaded(f.body, hash)) {
            drop(peer, f.type, LobbyRefusal::BadRequest);
            return true;
        }
        if (!loaded_[slot]) data_hash_[slot] = hash;
        loaded_[slot] = true;
        for (SlotProgress& mine : progress_)
            if (mine.slot == slot) mine.percent = 100;
    } else {
        result = LobbyRefusal::BadRequest;
    }
    if (result != LobbyRefusal::None) refuse(peer, f.type, result);
    return true;
}

std::vector<LobbyOut> LobbyHost::take_out() {
    flush_state();
    return std::exchange(out_, {});
}

std::vector<ChatLine> LobbyHost::take_chat() { return std::exchange(chat_, {}); }

LobbyClient::LobbyClient(LobbyClientConfig cfg) : cfg_(std::move(cfg)) {
    post(MsgType::Hello, encode_hello(Hello{cfg_.identity, cfg_.player_name}));
    post(MsgType::LobbyJoin, encode_join(cfg_.uid));
}

void LobbyClient::post(MsgType type, std::vector<uint8_t> body) { out_.push_back(Frame{type, std::move(body)}); }

void LobbyClient::shut(const std::string& reason, bool tell_host) {
    if (phase_ == LobbyPhase::Closed) return;
    phase_ = LobbyPhase::Closed;
    closed_reason_ = reason;
    countdown_ = 0;
    if (tell_host) post(MsgType::Leave, {});
}

void LobbyClient::request(const LobbyRequest& q) {
    if (phase_ == LobbyPhase::Lobby) post(q.type, encode_request(q));
}

void LobbyClient::report_map(const MapReport& m) {
    if (phase_ != LobbyPhase::Lobby) return;
    map_ = m;
    post(MsgType::MapReport, encode_map_report(m));
}

void LobbyClient::chat(const std::string& text) {
    if (phase_ == LobbyPhase::Lobby || phase_ == LobbyPhase::Loading)
        post(MsgType::Chat, encode_chat(ChatLine{slot_, text}));
}

void LobbyClient::loaded(uint64_t data_hash) {
    if (phase_ != LobbyPhase::Loading || loaded_) return;
    loaded_ = true;
    percent_ = 100;
    post(MsgType::Loaded, encode_loaded(data_hash));
}

void LobbyClient::leave() { shut("left", true); }

void LobbyClient::pump(double now_ms) {
    if (phase_ != LobbyPhase::Loading || loaded_ || (reported_ && now_ms < next_report_)) return;
    reported_ = true;
    next_report_ = now_ms + cfg_.loading_ms;
    post(MsgType::Loading, encode_loading({SlotProgress{slot_, percent_}}));
}

bool LobbyClient::handle(const Frame& f) {
    const bool before_start = phase_ == LobbyPhase::Joining || phase_ == LobbyPhase::Lobby;
    switch (f.type) {
        case MsgType::Welcome: {
            Welcome w;
            return phase_ == LobbyPhase::Joining && decode_welcome(f.body, w);
        }
        case MsgType::Reject:
            if (!decode_reject(f.body, identity_refusals_)) return false;
            shut("different build", false);
            return true;
        case MsgType::LobbyRefuse:
            if (!decode_refuse(f.body, refusal_)) return false;
            if (refusal_.closing) shut("refused", false);
            return true;
        case MsgType::LobbySnapshot: {
            LobbySnapshot s;
            if (!before_start || !decode_snapshot(f.body, s)) return false;
            if (s.state.rev <= state_.rev) return true;
            state_ = std::move(s.state);
            slot_ = s.your_slot;
            countdown_ = 0;
            phase_ = LobbyPhase::Lobby;
            return true;
        }
        case MsgType::Chat: {
            ChatLine c;
            if (!decode_chat(f.body, c)) return false;
            store_chat(chat_, std::move(c));
            return true;
        }
        case MsgType::Countdown: {
            Countdown c;
            if (phase_ != LobbyPhase::Lobby || !decode_countdown(f.body, c)) return false;
            if (c.rev == state_.rev) countdown_ = c.seconds;
            return true;
        }
        case MsgType::Start: {
            StartMsg s;
            if (phase_ != LobbyPhase::Lobby || !decode_start(f.body, s)) return false;
            if (slot_ >= s.lobby.slots.size() || s.lobby.slots[slot_].controller != SlotController::Human) return false;
            if (!map_.present || s.lobby.map_sha256 != map_.sha256) {
                shut("different map", true);
                return true;
            }
            if (s.ruleset_hash != cfg_.identity.ruleset_hash) {
                shut("different rules", true);
                return true;
            }
            state_ = s.lobby;
            start_ = std::move(s);
            countdown_ = 0;
            phase_ = LobbyPhase::Loading;
            return true;
        }
        case MsgType::Loading: return phase_ == LobbyPhase::Loading && decode_loading(f.body, progress_);
        case MsgType::Go:
            if (phase_ != LobbyPhase::Loading || !decode_go(f.body, status_)) return false;
            if (status_.size() != state_.slots.size()) return false;
            phase_ = LobbyPhase::Playing;
            return true;
        case MsgType::Leave: shut("host left", false); return true;
        default: return false;
    }
}

bool LobbyClient::receive(const Frame& f) {
    if (phase_ == LobbyPhase::Closed) return true;
    if (phase_ == LobbyPhase::Playing) return false;
    if (!handle(f)) shut("bad message", true);
    return true;
}

std::vector<Frame> LobbyClient::take_out() { return std::exchange(out_, {}); }

std::vector<ChatLine> LobbyClient::take_chat() { return std::exchange(chat_, {}); }

}

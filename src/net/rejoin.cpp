#include "omc/net/rejoin.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <random>
#include <utility>

#include "byte_codec.hpp"

namespace omc::net {

namespace {

constexpr uint32_t kTicketMagic = 0x314B4A52;
constexpr std::size_t kMaxRecord = std::size_t(24) << 20;
constexpr uint32_t kReportTurns = 64;
constexpr uint32_t kNoteMagic = 0x314E4A52;
constexpr std::size_t kMaxAwaySeats = 16;
constexpr std::size_t kRecentHashes = 64;
constexpr std::size_t kNoteText = 255;
constexpr std::size_t kUnpackBelow = std::size_t(8) << 20;
constexpr std::size_t kMaxPacked = std::size_t(32) << 20;
constexpr std::size_t kMaxQueued = std::size_t(128) << 20;

bool limits_old() {
    static const bool kOld = std::getenv("OMC_NET_LIMITS_OLD") != nullptr;
    return kOld;
}

std::size_t held_bytes(const ArchivedTurn& t) {
    std::size_t n = sizeof(ArchivedTurn);
    for (const NetCommand& c : t.turn.cmds) n += sizeof(NetCommand) + c.bytes.size();
    return n;
}

template <std::size_t N>
bool same_secret(const std::array<uint8_t, N>& a, const std::array<uint8_t, N>& b) {
    uint8_t diff = 0;
    for (std::size_t i = 0; i < N; ++i) diff = uint8_t(diff | (a[i] ^ b[i]));
    return diff == 0;
}

std::vector<uint8_t> rest_of(const ByteReader& r) { return std::vector<uint8_t>(r.p, r.end); }

RejoinTicket read_ticket(ByteReader& r) {
    RejoinTicket t;
    if (r.u32() != kTicketMagic) r.ok = false;
    r.raw(t.game);
    t.slot = int32_t(r.u32());
    r.raw(t.token);
    return t;
}

}

std::vector<uint8_t> encode_ticket(const RejoinTicket& t) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(kTicketMagic);
    w.raw(t.game);
    w.u32(uint32_t(t.slot));
    w.raw(t.token);
    return o;
}

bool decode_ticket(const std::vector<uint8_t>& bytes, RejoinTicket& out) {
    ByteReader r = reader_over(bytes);
    const RejoinTicket t = read_ticket(r);
    if (!r.ok || r.p != r.end || t.slot < 0) return false;
    out = t;
    return true;
}

std::vector<uint8_t> encode_away(const std::vector<AwaySeat>& rows) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    const std::size_t n = std::min(rows.size(), kMaxAwaySeats);
    w.u8(uint8_t(n));
    for (std::size_t i = 0; i < n; ++i) {
        w.u8(uint8_t(rows[i].slot));
        w.u8(rows[i].returning ? 1 : 0);
        w.u32(rows[i].hold_ms);
    }
    return o;
}

bool decode_away(const std::vector<uint8_t>& body, std::vector<AwaySeat>& out) {
    ByteReader r = reader_over(body);
    const std::size_t n = r.u8();
    if (n > kMaxAwaySeats) return false;
    std::vector<AwaySeat> rows;
    for (std::size_t i = 0; i < n && r.ok; ++i) {
        AwaySeat a;
        a.slot = r.u8();
        a.returning = r.flag();
        a.hold_ms = r.u32();
        if (a.slot >= int32_t(kMaxAwaySeats) || (!rows.empty() && a.slot <= rows.back().slot)) return false;
        rows.push_back(a);
    }
    if (!r.ok || r.p != r.end) return false;
    out = std::move(rows);
    return true;
}

std::vector<uint8_t> encode_return_note(const ReturnNote& n) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(kNoteMagic);
    const std::vector<uint8_t> t = encode_ticket(n.ticket);
    o.insert(o.end(), t.begin(), t.end());
    w.text(n.address, kNoteText);
    w.u16(n.port);
    w.text(n.map_name, kNoteText);
    w.u64(uint64_t(n.saved_at));
    return o;
}

bool decode_return_note(const std::vector<uint8_t>& bytes, ReturnNote& out) {
    ByteReader r = reader_over(bytes);
    if (r.u32() != kNoteMagic) return false;
    ReturnNote n;
    n.ticket = read_ticket(r);
    n.address = r.text(kNoteText);
    n.port = r.u16();
    n.map_name = r.text(kNoteText);
    n.saved_at = int64_t(r.u64());
    if (!r.ok || r.p != r.end || n.ticket.slot < 0 || n.address.empty() || n.port == 0) return false;
    out = std::move(n);
    return true;
}

MatchKeys MatchKeys::make(const std::vector<int32_t>& slots, const RandomWord& random) {
    std::random_device device;
    const auto fill = [&](std::array<uint8_t, 16>& a) {
        for (std::size_t i = 0; i < a.size(); i += 4) {
            const uint32_t v = random ? random() : uint32_t(device());
            for (std::size_t k = 0; k < 4; ++k) a[i + k] = uint8_t(v >> (8 * k));
        }
    };
    MatchKeys keys;
    fill(keys.game);
    for (const int32_t s : slots) fill(keys.tokens[s]);
    return keys;
}

RejoinTicket MatchKeys::ticket(int32_t slot) const {
    const auto it = tokens.find(slot);
    return it == tokens.end() ? RejoinTicket{} : RejoinTicket{game, slot, it->second};
}

bool MatchKeys::admits(const RejoinTicket& t) const {
    const auto it = tokens.find(t.slot);
    return t.game == game && it != tokens.end() && same_secret(it->second, t.token);
}

const char* rejoin_refusal_text(RejoinRefusal r) {
    switch (r) {
        case RejoinRefusal::None: return "none";
        case RejoinRefusal::BadRequest: return "bad request";
        case RejoinRefusal::WrongGame: return "this match is over";
        case RejoinRefusal::BadToken: return "wrong key";
        case RejoinRefusal::SeatClosed: return "the player has left this match";
        case RejoinRefusal::IdentityDiffers: return "different version or data";
        case RejoinRefusal::Replaced: return "a newer connection took over";
        case RejoinRefusal::TimedOut: return "no progress";
        case RejoinRefusal::DataDiffers: return "different map data";
        case RejoinRefusal::BadArchive: return "damaged turn archive";
        case RejoinRefusal::ReplayDiffers: return "the replayed match differs";
    }
    return "unknown";
}

RejoinHost::RejoinHost(RejoinHostConfig cfg, MatchKeys keys, SeatLookup seats)
    : cfg_(std::move(cfg)), keys_(std::move(keys)), seats_(std::move(seats)), archive_(keys_.game) {
    cfg_.window_frames = std::max<uint32_t>(cfg_.window_frames, 1);
    cfg_.frame_bytes = std::min(std::max<uint32_t>(cfg_.frame_bytes, 1), kMaxFrameBody / 2);
}

void RejoinHost::post(int32_t peer, MsgType type, std::vector<uint8_t> body, bool last) {
    out_.push_back(RejoinOut{peer, Frame{type, std::move(body)}, last});
}

void RejoinHost::refuse(int32_t peer, RejoinRefusal why, const std::vector<app::IdentityRefusal>& detail) {
    std::vector<uint8_t> o{uint8_t(why)};
    const std::vector<uint8_t> rows = encode_reject(detail);
    o.insert(o.end(), rows.begin(), rows.end());
    post(peer, kMsgRejoinRefuse, std::move(o), true);
}

void RejoinHost::end_session(int32_t peer, RejoinRefusal why) {
    const auto it = sessions_.find(peer);
    if (it == sessions_.end()) return;
    const int32_t slot = it->second.slot;
    sessions_.erase(it);
    events_.erase(std::remove_if(events_.begin(), events_.end(),
                                 [&](const RejoinEvent& e) {
                                     return e.peer == peer && e.kind == RejoinEventKind::Returned;
                                 }),
                  events_.end());
    events_.push_back(RejoinEvent{RejoinEventKind::Failed, peer, slot, why});
}

void RejoinHost::turn_released(const Turn& t) {
    if (!archive_.append(t)) return;
    for (auto& [peer, s] : sessions_) {
        if (s.live) post(peer, MsgType::TurnMsg, encode_turn(t));
        else if (s.tail_taken) s.waiting.push_back(t);
    }
}

void RejoinHost::turn_hashed(uint32_t turn, uint64_t hash) {
    if (archive_.set_hash(turn, hash)) settle();
}

void RejoinHost::ask(int32_t peer, const Frame& f, double now_ms) {
    ByteReader r = reader_over(f.body);
    const RejoinTicket t = read_ticket(r);
    Hello h;
    if (!r.ok || !decode_hello(rest_of(r), h)) {
        refuse(peer, RejoinRefusal::BadRequest);
        return;
    }
    if (t.game != keys_.game) {
        refuse(peer, RejoinRefusal::WrongGame);
        return;
    }
    if (!keys_.admits(t)) {
        refuse(peer, RejoinRefusal::BadToken);
        return;
    }
    const std::vector<app::IdentityRefusal> bad = app::compare_session_identity(cfg_.identity, h.identity, false);
    if (!bad.empty()) {
        refuse(peer, RejoinRefusal::IdentityDiffers, bad);
        return;
    }
    SeatState seat;
    if (!seats_ || !seats_(t.slot, seat)) {
        refuse(peer, RejoinRefusal::SeatClosed);
        return;
    }
    std::vector<int32_t> older;
    for (const auto& [id, s] : sessions_)
        if (s.slot == t.slot) older.push_back(id);
    for (const int32_t id : older) {
        refuse(id, RejoinRefusal::Replaced);
        end_session(id, RejoinRefusal::Replaced);
    }
    Session s;
    s.slot = t.slot;
    s.moved = now_ms;
    s.head = archive_root(keys_.game);
    sessions_[peer] = std::move(s);
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(uint32_t(t.slot));
    w.u64(uint64_t(seat.last_ack));
    w.u32(seat.next_seq);
    w.u64(cfg_.data_hash);
    w.u32(archive_.next_turn());
    o.insert(o.end(), cfg_.start.begin(), cfg_.start.end());
    post(peer, kMsgRejoinAccept, std::move(o));
    events_.push_back(RejoinEvent{RejoinEventKind::Started, peer, t.slot, RejoinRefusal::None});
}

bool RejoinHost::follow(Session& s, const Frame& f, double now_ms) {
    ByteReader r = reader_over(f.body);
    if (f.type == kMsgRejoinProgress) {
        const uint32_t frames = r.u32();
        const uint32_t turns = r.u32();
        if (!r.ok || r.p != r.end || frames < s.confirmed || frames > s.sent || turns < s.replayed ||
            turns > archive_.next_turn())
            return false;
        if (frames > s.confirmed || turns > s.replayed) s.moved = now_ms;
        s.confirmed = frames;
        s.replayed = turns;
        return true;
    }
    if (f.type == kMsgRejoinCaughtUp) {
        s.claim_turns = r.u32();
        s.claim_hash = r.u64();
        const std::size_t n = r.u8();
        if (n > kRecentHashes) return false;
        for (std::size_t i = 0; i < n && r.ok; ++i) {
            const uint32_t turn = r.u32();
            s.recent.push_back(TurnAck{turn, r.u64()});
        }
        if (!r.ok || r.p != r.end || !s.live || s.caught_up || s.claim_turns < s.live_from ||
            s.claim_turns > archive_.next_turn())
            return false;
        s.caught_up = true;
        s.moved = s.claimed_at = now_ms;
        return true;
    }
    return false;
}

bool RejoinHost::receive(int32_t peer, const Frame& f, double now_ms) {
    const auto it = sessions_.find(peer);
    if (it == sessions_.end()) {
        if (f.type != kMsgRejoinAsk) return false;
        ask(peer, f, now_ms);
        return true;
    }
    if (f.type == kMsgRejoinAbort) {
        const uint8_t why = f.body.size() == 1 ? f.body[0] : uint8_t(RejoinRefusal::BadRequest);
        end_session(peer, why <= uint8_t(kLastRejoinRefusal) ? RejoinRefusal(why) : RejoinRefusal::BadRequest);
        return true;
    }
    if (it->second.returned && f.type != kMsgRejoinProgress) return false;
    if (!follow(it->second, f, now_ms)) {
        refuse(peer, RejoinRefusal::BadRequest);
        end_session(peer, RejoinRefusal::BadRequest);
    } else {
        settle();
    }
    return true;
}

void RejoinHost::disconnected(int32_t peer) {
    out_.erase(std::remove_if(out_.begin(), out_.end(), [&](const RejoinOut& o) { return o.peer == peer; }), out_.end());
    end_session(peer, RejoinRefusal::None);
}

void RejoinHost::close_seat(int32_t slot) {
    keys_.tokens.erase(slot);
    std::vector<int32_t> gone;
    for (const auto& [peer, s] : sessions_)
        if (s.slot == slot) gone.push_back(peer);
    for (const int32_t peer : gone) {
        refuse(peer, RejoinRefusal::SeatClosed);
        end_session(peer, RejoinRefusal::SeatClosed);
    }
}

bool RejoinHost::serving(int32_t slot) const {
    return std::any_of(sessions_.begin(), sessions_.end(), [&](const auto& p) { return p.second.slot == slot; });
}

bool RejoinHost::next_record(Session& s) {
    const ArchiveBlock* b = nullptr;
    if (!s.tail_taken && s.next_block < archive_.blocks().size()) {
        b = &archive_.blocks()[s.next_block++];
    } else {
        if (!s.tail_taken) {
            s.tail_taken = true;
            s.tail = archive_.tail();
            s.live_from = archive_.next_turn();
        }
        if (s.next_tail == s.tail.size()) return false;
        b = &s.tail[s.next_tail++];
    }
    s.head = b->digest;
    s.record = encode_block(*b);
    s.record_at = 0;
    return true;
}

void RejoinHost::feed(int32_t peer, Session& s) {
    while (!s.live && s.sent - s.confirmed < cfg_.window_frames) {
        if (s.record_at == s.record.size() && !next_record(s)) {
            std::vector<uint8_t> o;
            ByteWriter w{o};
            w.u32(s.live_from);
            w.raw(s.head);
            post(peer, kMsgRejoinLive, std::move(o));
            s.live = true;
            s.tail.clear();
            for (const Turn& t : s.waiting) post(peer, MsgType::TurnMsg, encode_turn(t));
            s.waiting.clear();
            return;
        }
        const std::size_t n = std::min<std::size_t>(cfg_.frame_bytes, s.record.size() - s.record_at);
        std::vector<uint8_t> o;
        ByteWriter w{o};
        w.u32(s.sent++);
        w.u32(uint32_t(s.record.size()));
        w.u32(uint32_t(s.record_at));
        const auto from = s.record.begin() + std::ptrdiff_t(s.record_at);
        o.insert(o.end(), from, from + std::ptrdiff_t(n));
        s.record_at += n;
        post(peer, kMsgRejoinData, std::move(o));
    }
}

bool RejoinHost::judge(const Session& s, bool& same) const {
    uint64_t own = 0;
    if (s.claim_turns == 0 || archive_.hash_at(s.claim_turns - 1, own)) {
        same = own == s.claim_hash;
        return true;
    }
    uint32_t turn = 0;
    if (!s.waited || !archive_.newest_hash(turn, own)) return false;
    for (const TurnAck& a : s.recent)
        if (a.turn == turn) {
            same = a.hash == own;
            return true;
        }
    return false;
}

void RejoinHost::settle() {
    std::vector<int32_t> wrong;
    for (auto& [peer, s] : sessions_) {
        bool same = false;
        if (!s.caught_up || s.returned || !judge(s, same)) continue;
        if (!same) {
            wrong.push_back(peer);
            continue;
        }
        s.returned = true;
        post(peer, kMsgRejoinDone, {});
        events_.push_back(RejoinEvent{RejoinEventKind::Returned, peer, s.slot, RejoinRefusal::None});
    }
    for (const int32_t peer : wrong) {
        refuse(peer, RejoinRefusal::ReplayDiffers);
        end_session(peer, RejoinRefusal::ReplayDiffers);
    }
}

void RejoinHost::pump(double now_ms) {
    std::vector<int32_t> late;
    bool waited = false;
    for (auto& [peer, s] : sessions_) {
        feed(peer, s);
        if (s.caught_up && !s.waited && now_ms - s.claimed_at >= cfg_.hash_wait_ms) waited = s.waited = true;
        if (!s.returned && now_ms - s.moved > cfg_.stall_ms) late.push_back(peer);
    }
    for (const int32_t peer : late) {
        refuse(peer, RejoinRefusal::TimedOut);
        end_session(peer, RejoinRefusal::TimedOut);
    }
    if (waited) settle();
}

std::vector<RejoinOut> RejoinHost::take_out() { return std::exchange(out_, {}); }

std::vector<RejoinEvent> RejoinHost::take_events() {
    std::vector<RejoinEvent> now, later;
    for (const RejoinEvent& e : events_) {
        if (e.kind == RejoinEventKind::Returned && !out_.empty()) {
            later.push_back(e);
            continue;
        }
        if (e.kind == RejoinEventKind::Returned) sessions_.erase(e.peer);
        now.push_back(e);
    }
    events_ = std::move(later);
    return now;
}

RejoinClient::RejoinClient(const RejoinTicket& ticket, const Hello& hello) : ticket_(ticket), reader_(ticket.game) {
    std::vector<uint8_t> o = encode_ticket(ticket);
    const std::vector<uint8_t> h = encode_hello(hello);
    o.insert(o.end(), h.begin(), h.end());
    out_.push_back(Frame{kMsgRejoinAsk, std::move(o)});
}

void RejoinClient::fail(RejoinRefusal why, const std::string& detail, bool tell) {
    if (stage_ == RejoinStage::Failed) return;
    stage_ = RejoinStage::Failed;
    reason_ = why;
    detail_ = detail;
    queue_.clear();
    later_.clear();
    packed_.clear();
    record_.clear();
    queued_bytes_ = packed_bytes_ = 0;
    if (tell) out_.push_back(Frame{kMsgRejoinAbort, {uint8_t(why)}});
}

void RejoinClient::progress() {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(confirmed_);
    w.u32(replayed_);
    reported_ = replayed_;
    frames_reported_ = confirmed_;
    out_.push_back(Frame{kMsgRejoinProgress, std::move(o)});
}

void RejoinClient::unpack() {
    while (!packed_.empty() && (queue_.empty() || queued_bytes_ < kUnpackBelow || limits_old())) {
        const Packed p = std::move(packed_.front());
        packed_.pop_front();
        packed_bytes_ -= p.block.packed.size();
        std::vector<ArchivedTurn> turns;
        if (!reader_.open(p.block, turns)) {
            fail(RejoinRefusal::BadArchive, reader_.error(), true);
            return;
        }
        for (ArchivedTurn& t : turns) {
            queued_bytes_ += held_bytes(t);
            queue_.push_back(std::move(t));
        }
        confirmed_ = p.frames;
    }
    if (!packed_.empty()) return;
    confirmed_ = frames_;
    std::move(later_.begin(), later_.end(), std::back_inserter(queue_));
    later_.clear();
}

void RejoinClient::take_data(const Frame& f) {
    ByteReader r = reader_over(f.body);
    const uint32_t index = r.u32();
    const uint32_t total = r.u32();
    const uint32_t offset = r.u32();
    const std::size_t n = std::size_t(r.end - r.p);
    if (!r.ok || live_ || index != frames_ || offset != record_.size() || n == 0 || total > kMaxRecord ||
        n > total - std::min<std::size_t>(offset, total) || (offset > 0 && total != record_size_)) {
        fail(RejoinRefusal::BadArchive, "bad data frame", true);
        return;
    }
    record_size_ = total;
    record_.insert(record_.end(), r.p, r.end);
    ++frames_;
    if (record_.size() == total) {
        ArchiveBlock b;
        if (!decode_block(record_, b) || !reader_.link(b)) {
            fail(RejoinRefusal::BadArchive, reader_.error().empty() ? "bad block" : reader_.error(), true);
            return;
        }
        record_.clear();
        packed_bytes_ += b.packed.size();
        packed_.push_back(Packed{std::move(b), frames_});
    }
    if (packed_bytes_ + record_.size() > kMaxPacked && !limits_old()) {
        fail(RejoinRefusal::BadArchive, "too much data", true);
        return;
    }
    unpack();
    if (stage_ != RejoinStage::Failed) progress();
}

void RejoinClient::take_live(const Frame& f) {
    ByteReader r = reader_over(f.body);
    const uint32_t next = r.u32();
    core::Sha256Digest head{};
    r.raw(head);
    if (!r.ok || r.p != r.end || live_ || !record_.empty() || next != reader_.next_turn() || head != reader_.head()) {
        fail(RejoinRefusal::BadArchive, "archive is not complete", true);
        return;
    }
    live_ = true;
    next_turn_ = next;
}

bool RejoinClient::receive(const Frame& f) {
    const bool own = f.type >= kMsgRejoinRefuse && f.type <= kMsgRejoinDone;
    if (stage_ == RejoinStage::Failed) return own || f.type == MsgType::TurnMsg;
    if (stage_ == RejoinStage::Done) return false;
    if (f.type == kMsgRejoinRefuse) {
        const uint8_t why = f.body.empty() ? uint8_t(0) : f.body[0];
        const RejoinRefusal reason =
            why > 0 && why <= uint8_t(kLastRejoinRefusal) ? RejoinRefusal(why) : RejoinRefusal::BadRequest;
        if (!f.body.empty()) decode_reject(std::vector<uint8_t>(f.body.begin() + 1, f.body.end()), identity_);
        fail(reason, rejoin_refusal_text(reason), false);
        return true;
    }
    if (stage_ == RejoinStage::Asking) {
        if (!own) return false;
        ByteReader r = reader_over(f.body);
        RejoinAccept a;
        a.slot = int32_t(r.u32());
        a.seat.last_ack = int64_t(r.u64());
        a.seat.next_seq = r.u32();
        a.data_hash = r.u64();
        a.turns = r.u32();
        if (f.type != kMsgRejoinAccept || !r.ok || a.slot != ticket_.slot || a.seat.last_ack < -1 ||
            a.seat.last_ack >= int64_t(a.turns)) {
            fail(RejoinRefusal::BadRequest, "bad answer", true);
            return true;
        }
        a.start = rest_of(r);
        accept_ = std::move(a);
        stage_ = RejoinStage::Loading;
        return true;
    }
    if (f.type == kMsgRejoinData) {
        take_data(f);
        return true;
    }
    if (f.type == kMsgRejoinLive) {
        take_live(f);
        return true;
    }
    if (f.type == MsgType::TurnMsg) {
        ArchivedTurn t;
        if (!live_ || !decode_turn(f.body, t.turn) || t.turn.n != next_turn_) {
            fail(RejoinRefusal::BadArchive, "bad live turn", true);
            return true;
        }
        ++next_turn_;
        queued_bytes_ += held_bytes(t);
        if (queued_bytes_ > kMaxQueued && !limits_old()) {
            fail(RejoinRefusal::BadArchive, "too many live turns", true);
            return true;
        }
        (packed_.empty() ? queue_ : later_).push_back(std::move(t));
        return true;
    }
    if (f.type == kMsgRejoinDone && stage_ == RejoinStage::CaughtUp) {
        stage_ = RejoinStage::Done;
        return true;
    }
    if (own) fail(RejoinRefusal::BadRequest, "message out of order", true);
    return own;
}

void RejoinClient::loaded(uint64_t data_hash, const TurnConfig& cfg) {
    if (stage_ != RejoinStage::Loading) return;
    if (data_hash != accept_.data_hash) {
        fail(RejoinRefusal::DataDiffers, rejoin_refusal_text(RejoinRefusal::DataDiffers), true);
        return;
    }
    cfg_ = cfg;
    turns_ = TurnClient(cfg);
    stage_ = RejoinStage::Replaying;
}

bool RejoinClient::needs_hash(const ArchivedTurn& t) const {
    if (int64_t(t.turn.n) >= accept_.seat.last_ack || (t.turn.n + 1) % stride_ == 0) return true;
    return queue_.empty() || queue_.front().turn.ticks == 0;
}

int32_t RejoinClient::run(RejoinTarget& game, int32_t max_ticks) {
    if (stage_ != RejoinStage::Replaying && stage_ != RejoinStage::CaughtUp) return 0;
    int32_t ran = 0;
    while (ran < max_ticks) {
        unpack();
        if (stage_ == RejoinStage::Failed || queue_.empty()) break;
        const ArchivedTurn t = std::move(queue_.front());
        queue_.pop_front();
        queued_bytes_ -= held_bytes(t);
        if ((t.turn.ticks != 0 && t.turn.ticks != cfg_.turn_ticks) || !turns_.receive(t.turn)) {
            fail(RejoinRefusal::BadArchive, "turn " + std::to_string(t.turn.n) + " is not valid", true);
            return ran;
        }
        for (const Turn& due : turns_.take_due())
            if (!game.apply(due)) {
                fail(RejoinRefusal::BadArchive, "turn " + std::to_string(t.turn.n) + " cannot be applied", true);
                return ran;
            }
        const bool hashed = t.turn.ticks > 0 && needs_hash(t);
        for (int32_t i = 0; i < t.turn.ticks; ++i) {
            game.tick();
            ++ran;
            const bool ends = i + 1 == t.turn.ticks;
            const uint64_t hash = ends && hashed ? game.state_hash() : 0;
            if (ends) last_hash_ = hash;
            turns_.stepped(hash);
        }
        if (t.hashed && (hashed || t.turn.ticks == 0) && t.hash != last_hash_) {
            fail(RejoinRefusal::ReplayDiffers, "turn " + std::to_string(t.turn.n) + " differs", true);
            return ran;
        }
        if (int64_t(t.turn.n) >= accept_.seat.last_ack) {
            if (recent_.size() == kRecentHashes) recent_.erase(recent_.begin());
            recent_.push_back(TurnAck{t.turn.n, last_hash_});
        }
        for (const TurnAck& a : turns_.take_acks())
            if (int64_t(a.turn) > accept_.seat.last_ack) acks_.push_back(a);
        ++replayed_;
        if (replayed_ - reported_ >= kReportTurns || confirmed_ != frames_reported_) progress();
    }
    if (queue_.empty() && packed_.empty()) check_caught_up();
    return ran;
}

void RejoinClient::check_caught_up() {
    if (stage_ != RejoinStage::Replaying || !live_) return;
    stage_ = RejoinStage::CaughtUp;
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(next_turn_);
    w.u64(last_hash_);
    w.u8(uint8_t(recent_.size()));
    for (const TurnAck& a : recent_) {
        w.u32(a.turn);
        w.u64(a.hash);
    }
    out_.push_back(Frame{kMsgRejoinCaughtUp, std::move(o)});
}

std::vector<Frame> RejoinClient::take_out() { return std::exchange(out_, {}); }

std::vector<Turn> RejoinClient::pending() const {
    std::vector<Turn> out;
    for (const ArchivedTurn& t : queue_) out.push_back(t.turn);
    return out;
}

TurnClient RejoinClient::take_turns() {
    for (ArchivedTurn& t : queue_) turns_.receive(std::move(t.turn));
    queue_.clear();
    queued_bytes_ = 0;
    return std::move(turns_);
}

std::vector<TurnAck> RejoinClient::take_acks() { return std::exchange(acks_, {}); }

}

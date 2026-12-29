#include "omc/net/turn_scheduler.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>

namespace omc::net {

double TurnConfig::interval_for(int32_t turn_ticks, double ticks_per_second) {
    if (ticks_per_second <= 0.0) return 0.0;
    return double(turn_ticks) * 1000.0 / ticks_per_second;
}

int32_t PauseBook::count(int32_t slot) const {
    const auto it = used.find(slot);
    return it == used.end() ? 0 : it->second;
}

std::vector<uint8_t> PauseBook::rule(const NetCommand& c, double now_ms, int32_t limit, double hold_ms) {
    const bool on = c.kind == NetCommandKind::Pause;
    const bool granted = on ? may_pause(c.slot, limit) : may_resume(c.slot, now_ms, hold_ms);
    if (granted && on) {
        ++used[c.slot];
        by = c.slot;
        since = now_ms;
    }
    if (granted) paused = on;
    return {uint8_t(granted ? 1 : 0), uint8_t(count(c.slot))};
}

bool PauseBook::follow(const NetCommand& c, double now_ms, int32_t limit) {
    if (c.bytes.size() != 2 || c.bytes[0] > 1 || int32_t(c.bytes[1]) > limit) return false;
    used[c.slot] = c.bytes[1];
    if (c.bytes[0] == 0) return true;
    paused = c.kind == NetCommandKind::Pause;
    if (paused) {
        by = c.slot;
        since = now_ms;
    }
    return true;
}

TurnHost::TurnHost(TurnConfig cfg, std::vector<int32_t> playing_slots) : cfg_(cfg) {
    for (int32_t s : playing_slots) slots_[s] = Slot{};
}

void TurnHost::start(double now_ms) {
    started_ = true;
    next_due_ = now_ms;
}

SubmitResult TurnHost::submit(const NetCommand& c) {
    auto it = slots_.find(c.slot);
    if (it == slots_.end() || !it->second.playing || it->second.kicked) return SubmitResult::NotPlaying;
    Slot& s = it->second;
    if (c.seq < s.next_seq) return SubmitResult::Duplicate;
    if (c.seq > s.next_seq) return SubmitResult::Gap;
    ++s.next_seq;
    const bool oversized = int64_t(c.bytes.size()) > cfg_.max_bytes_per_slot ||
                           int64_t(c.bytes.size()) + 13 + 16 > cfg_.max_turn_body;
    if (oversized || (validator_ && !validator_(c))) {
        ++s.strikes;
        if (s.strikes >= cfg_.strikes_to_kick) {
            remove_slot(s);
            return SubmitResult::Kicked;
        }
        return SubmitResult::Rejected;
    }
    if (s.queued >= cfg_.max_queued_per_slot) {
        remove_slot(s);
        return SubmitResult::Flood;
    }
    ++s.queued;
    incoming_.push_back(c);
    return SubmitResult::Queued;
}

void TurnHost::leave(int32_t slot) {
    auto it = slots_.find(slot);
    if (it == slots_.end() || !it->second.playing) return;
    it->second.playing = false;
    settle_hashes();
}

void TurnHost::purge(int32_t slot) {
    incoming_.erase(std::remove_if(incoming_.begin(), incoming_.end(), [&](const NetCommand& c) { return c.slot == slot; }),
                    incoming_.end());
}

void TurnHost::drop(int32_t slot) {
    auto it = slots_.find(slot);
    if (it == slots_.end() || it->second.gone) return;
    it->second.gone = true;
    it->second.playing = false;
    it->second.queued = 0;
    NetCommand end{slot, 0, NetCommandKind::Drop, {}};
    for (const NetCommand& c : incoming_)
        if (c.slot == slot && (c.kind == NetCommandKind::Leave || c.kind == NetCommandKind::Surrender))
            end = NetCommand{slot, c.seq, NetCommandKind::Leave, {}};
    purge(slot);
    injected_.push_back(std::move(end));
    settle_hashes();
}

void TurnHost::resume_at(uint32_t turn, bool paused, int32_t slot, uint32_t next_seq) {
    next_turn_ = turn;
    paused_ = paused;
    auto it = slots_.find(slot);
    if (it == slots_.end()) return;
    it->second.ack = int64_t(turn) - 1;
    it->second.next_seq = next_seq;
}

void TurnHost::wait_for(int32_t slot, bool on) {
    auto it = slots_.find(slot);
    if (it != slots_.end()) it->second.awaited = on;
}

bool TurnHost::waiting_for(int32_t slot) const {
    auto it = slots_.find(slot);
    return it != slots_.end() && it->second.playing && it->second.ack < int64_t(next_turn_) - 1;
}

bool TurnHost::held_up_by(int32_t slot) const {
    auto it = slots_.find(slot);
    return it != slots_.end() && it->second.playing && it->second.ack < int64_t(next_turn_) - cfg_.sync_limit;
}

int64_t TurnHost::last_ack(int32_t slot) const {
    auto it = slots_.find(slot);
    return it == slots_.end() ? -1 : it->second.ack;
}

uint32_t TurnHost::next_seq(int32_t slot) const {
    auto it = slots_.find(slot);
    return it == slots_.end() ? 0 : it->second.next_seq;
}

bool TurnHost::ending(int32_t slot) const {
    return std::any_of(incoming_.begin(), incoming_.end(), [&](const NetCommand& c) {
        return c.slot == slot && (c.kind == NetCommandKind::Leave || c.kind == NetCommandKind::Surrender);
    });
}

bool TurnHost::playing(int32_t slot) const {
    auto it = slots_.find(slot);
    return it != slots_.end() && it->second.playing;
}

void TurnHost::remove_slot(Slot& s) {
    s.kicked = true;
    s.playing = false;
    settle_hashes();
}

void TurnHost::settle_hashes() {
    std::vector<uint32_t> turns;
    for (const auto& [turn, book] : hashes_) turns.push_back(turn);
    for (uint32_t turn : turns) compare_turn(turn);
}

bool TurnHost::can_release(uint32_t n) const {
    for (const auto& [id, s] : slots_)
        if (s.playing && s.awaited && s.ack < int64_t(n) - cfg_.sync_limit) return false;
    return true;
}

std::vector<int32_t> TurnHost::laggards() const {
    std::vector<int32_t> out;
    for (const auto& [id, s] : slots_)
        if (s.playing && s.awaited && s.ack < int64_t(next_turn_) - cfg_.sync_limit) out.push_back(id);
    return out;
}

int32_t TurnHost::strikes(int32_t slot) const {
    auto it = slots_.find(slot);
    return it == slots_.end() ? 0 : it->second.strikes;
}

bool TurnHost::kicked(int32_t slot) const {
    auto it = slots_.find(slot);
    return it != slots_.end() && it->second.kicked;
}

Turn TurnHost::emit() {
    Turn t;
    t.n = next_turn_++;
    std::map<int32_t, std::pair<int32_t, int32_t>> usage;
    std::set<int32_t> blocked;
    std::deque<NetCommand> leftover;
    int32_t estimated = 16;
    std::vector<int32_t> left;
    for (NetCommand& c : injected_) {
        estimated += 13 + int32_t(c.bytes.size());
        t.cmds.push_back(std::move(c));
    }
    injected_.clear();
    while (!incoming_.empty()) {
        NetCommand c = std::move(incoming_.front());
        incoming_.pop_front();
        if (blocked.count(c.slot)) {
            leftover.push_back(std::move(c));
            continue;
        }
        auto& u = usage[c.slot];
        const int32_t size = 13 + int32_t(c.bytes.size());
        if (u.first >= cfg_.max_commands_per_slot || u.second + int32_t(c.bytes.size()) > cfg_.max_bytes_per_slot ||
            estimated + size > cfg_.max_turn_body) {
            blocked.insert(c.slot);
            leftover.push_back(std::move(c));
            continue;
        }
        ++u.first;
        u.second += int32_t(c.bytes.size());
        estimated += size;
        auto it = slots_.find(c.slot);
        if (it != slots_.end() && it->second.queued > 0) --it->second.queued;
        const bool pausing = c.kind == NetCommandKind::Pause || c.kind == NetCommandKind::Resume;
        if (pausing && cfg_.max_pauses_per_slot > 0) {
            c.bytes = pauses_.rule(c, clock_ms_, cfg_.max_pauses_per_slot, cfg_.pause_hold_ms);
            paused_ = pauses_.paused;
        } else if (pausing) {
            paused_ = c.kind == NetCommandKind::Pause;
        }
        if (c.kind == NetCommandKind::Leave) {
            left.push_back(c.slot);
            blocked.insert(c.slot);
        }
        t.cmds.push_back(std::move(c));
    }
    incoming_ = std::move(leftover);
    for (const int32_t slot : left) {
        purge(slot);
        slots_[slot].gone = true;
        leave(slot);
    }
    t.ticks = (paused_ || desync_halt_) ? 0 : cfg_.turn_ticks;
    return t;
}

std::vector<Turn> TurnHost::poll(double now_ms) {
    std::vector<Turn> out;
    if (!started_ || cfg_.turn_interval_ms <= 0.0) return out;
    const double interval = cfg_.turn_interval_ms;
    clock_ms_ = now_ms;
    while (now_ms >= next_due_) {
        if (!can_release(next_turn_)) {
            if (stalled_since_ < 0) stalled_since_ = now_ms;
            next_due_ = now_ms + std::min(interval, 20.0);
            break;
        }
        out.push_back(emit());
        stalled_since_ = -1.0;
        next_due_ += (paused_ || desync_halt_) ? std::max(interval, cfg_.paused_turn_ms) : interval;
        if (now_ms - next_due_ > 2.0 * interval) next_due_ = now_ms + interval;
    }
    return out;
}

void TurnHost::record_hash(int32_t slot, uint32_t turn, uint64_t hash) {
    hashes_[turn][slot] = hash;
    compare_turn(turn);
}

void TurnHost::compare_turn(uint32_t turn) {
    auto found = hashes_.find(turn);
    if (found == hashes_.end()) return;
    const auto& book = found->second;
    for (const auto& [id, s] : slots_)
        if (s.playing && book.find(id) == book.end()) return;
    std::vector<DesyncGroup> groups;
    for (const auto& [id, h] : book) {
        auto it = slots_.find(id);
        if (it == slots_.end() || !it->second.playing) continue;
        bool placed = false;
        for (DesyncGroup& g : groups)
            if (g.hash == h) {
                g.slots.push_back(id);
                placed = true;
                break;
            }
        if (!placed) groups.push_back(DesyncGroup{h, {id}});
    }
    if (groups.size() > 1 && desync_turn_ < 0) {
        desync_turn_ = int64_t(turn);
        static const bool kReportOld = std::getenv("OMC_DESYNC_REPORT_OLD") != nullptr;
        if (!kReportOld) {
            desync_.turn = turn;
            desync_.groups = groups;
            std::size_t best = 0;
            bool tie = false;
            for (std::size_t i = 1; i < groups.size(); ++i) {
                if (groups[i].slots.size() > groups[best].slots.size()) {
                    best = i;
                    tie = false;
                } else if (groups[i].slots.size() == groups[best].slots.size()) {
                    tie = true;
                }
            }
            for (std::size_t i = 0; i < groups.size(); ++i)
                if (tie || i != best)
                    for (int32_t id : groups[i].slots) desync_.minority.push_back(id);
            std::sort(desync_.minority.begin(), desync_.minority.end());
            desync_halt_ = true;
        }
    }
    hashes_.erase(turn);
}

bool TurnHost::acknowledge(int32_t slot, uint32_t turn, uint64_t hash) {
    auto it = slots_.find(slot);
    if (it == slots_.end() || !it->second.playing || turn >= next_turn_) return false;
    if (int64_t(turn) > it->second.ack) it->second.ack = int64_t(turn);
    record_hash(slot, turn, hash);
    return true;
}

bool TurnClient::receive(Turn t) {
    if (failed_ || t.n != expect_ || t.ticks < 0) {
        failed_ = true;
        return false;
    }
    ++expect_;
    ticks_granted_ += t.ticks;
    queue_.push_back(std::move(t));
    return true;
}

std::vector<Turn> TurnClient::take_due() {
    std::vector<Turn> out;
    while (remaining_ == 0 && !queue_.empty()) {
        Turn t = std::move(queue_.front());
        queue_.pop_front();
        current_ = t.n;
        in_turn_ = true;
        ++applied_;
        remaining_ = t.ticks;
        if (t.ticks == 0) acks_.push_back(TurnAck{t.n, last_hash_});
        out.push_back(std::move(t));
    }
    return out;
}

void TurnClient::stepped(uint64_t hash) {
    if (remaining_ <= 0) {
        failed_ = true;
        return;
    }
    --remaining_;
    ++ticks_run_;
    last_hash_ = hash;
    if (remaining_ == 0) acks_.push_back(TurnAck{current_, hash});
}

std::vector<TurnAck> TurnClient::take_acks() {
    std::vector<TurnAck> out;
    out.swap(acks_);
    return out;
}

int32_t TurnClient::backlog_ticks() const {
    int32_t n = remaining_;
    for (const Turn& t : queue_) n += t.ticks;
    return n;
}

int32_t TurnClient::frame_ticks(int32_t clock_ticks) {
    const int32_t backlog = backlog_ticks();
    if (behind_)
        behind_ = backlog > cfg_.catch_up_until_ticks;
    else
        behind_ = backlog > cfg_.catch_up_above_ticks;
    int32_t want = std::min(std::max(clock_ticks, 0), cfg_.max_ticks_per_frame);
    if (behind_) want += std::min(cfg_.max_extra_ticks_per_frame, backlog - cfg_.catch_up_until_ticks);
    return std::min(want, backlog);
}

}

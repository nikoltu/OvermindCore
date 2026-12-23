#include "omc/net/discovery.hpp"

#include <algorithm>
#include <utility>

#include "byte_codec.hpp"

namespace omc::net {

namespace {

constexpr uint8_t kMagic[4] = {'O', 'M', 'C', 'L'};
constexpr std::size_t kNameLimit = 96;
constexpr std::size_t kMapNameLimit = 192;
constexpr std::size_t kBuildLimit = 64;
constexpr uint8_t kMaxGameSlots = 8;

ByteWriter start_packet(DiscoveryType type, std::vector<uint8_t>& out) {
    ByteWriter w{out};
    for (const uint8_t b : kMagic) w.u8(b);
    w.u16(kDiscoveryVersion);
    w.u8(uint8_t(type));
    return w;
}

void put_build(ByteWriter& w, const app::SessionIdentity& s) {
    w.u32(s.protocol);
    w.text(s.engine_version, kBuildLimit);
    w.text(s.commit, kBuildLimit);
    w.u8(s.dirty ? 1 : 0);
    w.text(s.diff_hash, kBuildLimit);
    w.text(s.install_build, kBuildLimit);
    w.u64(s.data_hash);
    w.u64(s.ruleset_hash);
    w.text(s.platform, kBuildLimit);
}

void get_build(ByteReader& r, app::SessionIdentity& s) {
    s.protocol = r.u32();
    s.engine_version = r.text(kBuildLimit);
    s.commit = r.text(kBuildLimit);
    s.dirty = r.flag();
    s.diff_hash = r.text(kBuildLimit);
    s.install_build = r.text(kBuildLimit);
    s.data_hash = r.u64();
    s.ruleset_hash = r.u64();
    s.platform = r.text(kBuildLimit);
}

}

std::vector<uint8_t> encode_search() {
    std::vector<uint8_t> o;
    start_packet(DiscoveryType::Search, o);
    o.resize(kMaxDatagram, 0);
    return o;
}

std::vector<uint8_t> encode_game_info(const GameInfo& g) {
    std::vector<uint8_t> o;
    ByteWriter w = start_packet(DiscoveryType::GameInfo, o);
    w.u64(g.game_id);
    w.text(g.host_name, kNameLimit);
    w.text(g.map_name, kMapNameLimit);
    w.raw(g.map_sha256);
    w.u8(g.used_slots);
    w.u8(g.total_slots);
    w.u16(g.game_port);
    put_build(w, g.build);
    return o;
}

std::vector<uint8_t> encode_game_gone(uint64_t game_id) {
    std::vector<uint8_t> o;
    ByteWriter w = start_packet(DiscoveryType::GameGone, o);
    w.u64(game_id);
    return o;
}

bool decode_datagram(const uint8_t* data, std::size_t len, Datagram& out) {
    if (len > kMaxDatagram) return false;
    ByteReader r{data, data + len};
    for (const uint8_t b : kMagic)
        if (r.u8() != b) return false;
    if (r.u16() != kDiscoveryVersion) return false;
    const uint8_t type = r.u8();
    if (!r.ok) return false;
    Datagram d;
    GameInfo& g = d.info;
    switch (type) {
        case uint8_t(DiscoveryType::Search): break;
        case uint8_t(DiscoveryType::GameGone): g.game_id = r.u64(); break;
        case uint8_t(DiscoveryType::GameInfo):
            g.game_id = r.u64();
            g.host_name = r.text(kNameLimit);
            g.map_name = r.text(kMapNameLimit);
            r.raw(g.map_sha256);
            g.used_slots = r.u8();
            g.total_slots = r.u8();
            g.game_port = r.u16();
            get_build(r, g.build);
            if (g.total_slots == 0 || g.total_slots > kMaxGameSlots || g.used_slots > g.total_slots ||
                g.game_port == 0)
                return false;
            break;
        default: return false;
    }
    if (!r.ok) return false;
    d.type = DiscoveryType(type);
    out = std::move(d);
    return true;
}

bool DiscoveryHost::open(const GameInfo& info, double now_ms) {
    close();
    if (!socket_.bind("", cfg_.port, true)) return false;
    if (!socket_.enable_broadcast(true)) {
        socket_.close();
        return false;
    }
    info_ = info;
    open_id_ = info.game_id;
    next_announce_ = now_ms;
    pump(now_ms);
    return true;
}

void DiscoveryHost::broadcast(const std::vector<uint8_t>& packet) {
    const std::vector<std::string> targets =
        cfg_.broadcast_override.empty() ? platform::ipv4_broadcast_addresses() : cfg_.broadcast_override;
    for (const std::string& t : targets) socket_.send_to({t, cfg_.port}, packet.data(), packet.size());
}

void DiscoveryHost::pump(double now_ms) {
    if (!is_open()) return;
    info_.game_id = open_id_;
    if (now_ms - reply_window_ >= 1000.0 || now_ms < reply_window_) {
        reply_window_ = now_ms;
        replies_ = 0;
    }
    const std::vector<uint8_t> reply = encode_game_info(info_);
    uint8_t buf[kMaxDatagram];
    platform::UdpEndpoint from;
    for (int i = 0; i < cfg_.max_reads_per_pump; ++i) {
        const long n = socket_.recv_from(buf, sizeof buf, from);
        if (n <= 0) break;
        Datagram d;
        if (!decode_datagram(buf, std::size_t(n), d) || d.type != DiscoveryType::Search) continue;
        if (std::size_t(n) < reply.size() || replies_ >= cfg_.max_replies_per_s) continue;
        ++replies_;
        socket_.send_to(from, reply.data(), reply.size());
    }
    if (now_ms < next_announce_) return;
    broadcast(reply);
    next_announce_ += cfg_.announce_ms;
    if (next_announce_ <= now_ms) next_announce_ = now_ms + cfg_.announce_ms;
}

void DiscoveryHost::close() {
    if (!is_open()) return;
    broadcast(encode_game_gone(open_id_));
    socket_.close();
}

void GameList::apply(const Datagram& d, const std::string& from, double now_ms) {
    if (d.type == DiscoveryType::Search) return;
    expire(now_ms);
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&](const GameEntry& e) { return e.info.game_id == d.info.game_id && e.address == from; });
    if (d.type == DiscoveryType::GameGone) {
        if (it != entries_.end()) entries_.erase(it);
        return;
    }
    if (it != entries_.end()) {
        it->info = d.info;
        it->last_heard_ms = now_ms;
    } else if (entries_.size() < max_entries_ &&
               std::size_t(std::count_if(entries_.begin(), entries_.end(),
                                         [&](const GameEntry& e) { return e.address == from; })) < max_per_address_) {
        entries_.push_back(GameEntry{d.info, from, now_ms});
    }
}

void GameList::expire(double now_ms) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const GameEntry& e) { return now_ms - e.last_heard_ms >= expiry_ms_; }),
                   entries_.end());
}

bool DiscoveryClient::open() {
    close();
    if (!query_.bind("", 0, false)) return false;
    if (!listen_.bind("", cfg_.port, true) || (cfg_.sweep_ms > 0.0 && !query_.enable_broadcast(true))) {
        close();
        return false;
    }
    next_sweep_ = 0.0;
    return true;
}

void DiscoveryClient::close() {
    listen_.close();
    query_.close();
    list_ = GameList(cfg_.expiry_ms, cfg_.max_entries, cfg_.max_per_address);
    search_ = SearchState::Idle;
}

bool DiscoveryClient::search_address(const std::string& address, double now_ms, uint16_t port) {
    search_ = SearchState::Idle;
    target_ = platform::UdpEndpoint{address, port ? port : cfg_.port};
    const std::vector<uint8_t> packet = encode_search();
    if (!query_.send_to(target_, packet.data(), packet.size())) return false;
    search_ = SearchState::Searching;
    search_started_ = now_ms;
    next_search_ = now_ms + cfg_.search_repeat_ms;
    return true;
}

void DiscoveryClient::drain(platform::UdpSocket& socket, bool replies, double now_ms) {
    uint8_t buf[kMaxDatagram];
    platform::UdpEndpoint from;
    for (int i = 0; i < cfg_.max_reads_per_pump; ++i) {
        const long n = socket.recv_from(buf, sizeof buf, from);
        if (n <= 0) return;
        Datagram d;
        if (!decode_datagram(buf, std::size_t(n), d)) continue;
        list_.apply(d, from.address, now_ms);
        if (replies && search_ == SearchState::Searching && d.type == DiscoveryType::GameInfo && from == target_) {
            search_ = SearchState::Found;
            found_ = GameEntry{d.info, from.address, now_ms};
        }
    }
}

void DiscoveryClient::pump(double now_ms) {
    drain(listen_, false, now_ms);
    drain(query_, true, now_ms);
    list_.expire(now_ms);
    if (cfg_.sweep_ms > 0.0 && now_ms >= next_sweep_) {
        next_sweep_ = now_ms + cfg_.sweep_ms;
        const std::vector<uint8_t> packet = encode_search();
        for (const std::string& ip :
             cfg_.broadcast_override.empty() ? platform::ipv4_broadcast_addresses() : cfg_.broadcast_override)
            query_.send_to(platform::UdpEndpoint{ip, cfg_.port}, packet.data(), packet.size());
    }
    if (search_ != SearchState::Searching) return;
    if (now_ms - search_started_ >= cfg_.search_give_up_ms) {
        search_ = SearchState::NotFound;
        return;
    }
    if (now_ms < next_search_) return;
    next_search_ = now_ms + cfg_.search_repeat_ms;
    const std::vector<uint8_t> packet = encode_search();
    query_.send_to(target_, packet.data(), packet.size());
}

}

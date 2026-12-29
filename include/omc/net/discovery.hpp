#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/session/session_identity.hpp"
#include "omc/net/wire.hpp"
#include "omc/platform/udp_socket.hpp"

namespace omc::net {

inline constexpr uint16_t kDefaultDiscoveryPort = 6121;
inline constexpr uint16_t kDiscoveryVersion = 1;
inline constexpr std::size_t kMaxDatagram = 1200;

enum class DiscoveryType : uint8_t { Search = 1, GameInfo = 2, GameGone = 3 };

struct GameInfo {
    uint64_t game_id = 0;
    std::string host_name;
    std::string map_name;
    core::Sha256Digest map_sha256{};
    uint8_t used_slots = 0;
    uint8_t total_slots = 0;
    uint16_t game_port = kDefaultGamePort;
    app::SessionIdentity build;
};

struct Datagram {
    DiscoveryType type = DiscoveryType::Search;
    GameInfo info;
};

std::vector<uint8_t> encode_search();
std::vector<uint8_t> encode_game_info(const GameInfo& g);
std::vector<uint8_t> encode_game_gone(uint64_t game_id);
bool decode_datagram(const uint8_t* data, std::size_t len, Datagram& out);

struct DiscoveryConfig {
    uint16_t port = kDefaultDiscoveryPort;
    double announce_ms = 2000.0;
    double expiry_ms = 6000.0;
    double search_repeat_ms = 1000.0;
    double search_give_up_ms = 6000.0;
    double sweep_ms = 0.0;
    std::size_t max_entries = 64;
    std::size_t max_per_address = 4;
    int max_reads_per_pump = 64;
    int max_replies_per_s = 20;
    std::vector<std::string> broadcast_override;
};

class DiscoveryHost {
public:
    explicit DiscoveryHost(DiscoveryConfig cfg = {}) : cfg_(std::move(cfg)) {}
    ~DiscoveryHost() { close(); }
    DiscoveryHost(const DiscoveryHost&) = delete;
    DiscoveryHost& operator=(const DiscoveryHost&) = delete;

    bool open(const GameInfo& info, double now_ms);
    void update(const GameInfo& info) { info_ = info; }
    void pump(double now_ms);
    void close();
    bool is_open() const { return socket_.valid(); }

private:
    void broadcast(const std::vector<uint8_t>& packet);

    DiscoveryConfig cfg_;
    platform::UdpSocket socket_;
    GameInfo info_;
    uint64_t open_id_ = 0;
    double next_announce_ = 0.0;
    double reply_window_ = 0.0;
    int replies_ = 0;
};

struct GameEntry {
    GameInfo info;
    std::string address;
    double last_heard_ms = 0.0;
};

class GameList {
public:
    explicit GameList(double expiry_ms = 6000.0, std::size_t max_entries = 64, std::size_t max_per_address = 4)
        : expiry_ms_(expiry_ms), max_entries_(max_entries), max_per_address_(max_per_address) {}

    void apply(const Datagram& d, const std::string& from, double now_ms);
    void expire(double now_ms);
    const std::vector<GameEntry>& entries() const { return entries_; }

private:
    double expiry_ms_;
    std::size_t max_entries_;
    std::size_t max_per_address_;
    std::vector<GameEntry> entries_;
};

enum class SearchState : uint8_t { Idle, Searching, Found, NotFound };

class DiscoveryClient {
public:
    explicit DiscoveryClient(DiscoveryConfig cfg = {})
        : cfg_(std::move(cfg)), list_(cfg_.expiry_ms, cfg_.max_entries, cfg_.max_per_address) {}

    bool open();
    void pump(double now_ms);
    void close();
    const std::vector<GameEntry>& games() const { return list_.entries(); }

    bool search_address(const std::string& address, double now_ms, uint16_t port = 0);
    SearchState search_state() const { return search_; }
    const GameEntry& search_result() const { return found_; }

private:
    void drain(platform::UdpSocket& socket, bool replies, double now_ms);

    DiscoveryConfig cfg_;
    GameList list_;
    platform::UdpSocket listen_;
    platform::UdpSocket query_;
    SearchState search_ = SearchState::Idle;
    platform::UdpEndpoint target_;
    double search_started_ = 0.0;
    double next_search_ = 0.0;
    double next_sweep_ = 0.0;
    GameEntry found_;
};

}

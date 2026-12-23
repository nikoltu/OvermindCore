#pragma once

#include <deque>
#include <map>
#include <memory>

#include "omc/app/net_play.hpp"
#include "omc/app/session_identity.hpp"
#include "omc/net/desync.hpp"
#include "omc/net/discovery.hpp"
#include "omc/net/hold_up.hpp"
#include "omc/net/lobby.hpp"
#include "omc/net/tcp_link.hpp"
#include "omc/net/turn_scheduler.hpp"

namespace omc::app {

struct NetSessionConfig {
    SessionIdentity identity;
    std::string player_name;
    net::SessionUid uid{};
    std::uint64_t host_seed = 0;
    std::uint16_t game_port = net::kDefaultGamePort;
    std::string listen_address;
    net::DiscoveryConfig discovery;
    net::LinkTimings timings;
    std::int32_t turn_ticks = 2;
    double lobby_silence_ms = 5000.0;
    double match_silence_ms = 130000.0;
    double countdown_ms = 3000.0;
    double load_limit_ms = 120000.0;
    double lag_show_ms = 2000.0;
    double lag_drop_ms = 30000.0;
    double lag_auto_ms = 120000.0;
    double linger_ms = 2000.0;
    double exit_wait_ms = 500.0;
    std::size_t max_unconfirmed = 2048;
    int max_pauses = 3;
    double pause_hold_ms = 30000.0;
    std::string report_dir;
};

class NetSession final : public NetPlay {
public:
    explicit NetSession(NetSessionConfig cfg);
    ~NetSession() override;
    NetSession(const NetSession&) = delete;
    NetSession& operator=(const NetSession&) = delete;

    void set_player_name(const std::string& name) override { cfg_.player_name = name; }

    void pump(double now_ms) override;
    NetStage stage() const override { return leaving_ ? NetStage::Idle : stage_; }
    const std::string& message() const override { return message_; }
    void close() override;

    bool browse(bool on) override;
    std::vector<NetGameRow> games() const override;
    bool host(const NetHostSetup& setup) override;
    bool join(const std::string& address, std::uint16_t port) override;
    void set_map_lookup(MapLookup lookup) override { lookup_ = std::move(lookup); }

    NetLobbyView lobby() const override;
    const std::vector<std::string>& chat_lines() const override { return chat_; }
    void set_race(int slot, LobbyRace race) override;
    void set_team(int slot, int team) override;
    void set_ready(bool ready) override;
    void set_slot(int slot, NetSlotKind kind, int difficulty) override;
    void kick(int slot) override;
    void say(const std::string& text) override;
    void start_match() override;
    void cancel_start() override;

    const NetStart& start() const override { return start_; }
    void set_progress(int percent) override;
    void loaded(std::uint64_t data_hash) override;

    NetStatus status() const override;
    void send_order(const TimedOrder& t) override;
    void request_pause(bool on) override;
    void surrender() override;
    void leave() override;
    void drop_lagging() override;
    int advance(NetGame& game, double dt_ms) override;
    double tick_phase_ms() const override { return accum_ms_; }

    std::uint16_t listen_port() const { return listener_ ? listener_->port() : std::uint16_t(0); }
    bool hosting_turns() const { return turn_host_ != nullptr; }
    std::int64_t ticks_run() const { return turns_ ? turns_->ticks_run() : 0; }
    const std::string& report_path() const { return report_path_; }
    bool idle() const { return stage_ == NetStage::Idle && !leaving_; }

private:
    struct Link {
        std::unique_ptr<net::TcpLink> tcp;
        int player = -1;
        bool closing = false;
        double close_at = 0.0;
    };
    struct Watch {
        std::int64_t ack = -1;
        double since = 0.0;
        double lag = 0.0;
        net::HoldUp held;
    };

    void fail(const std::string& why);
    void lose(const std::string& why);
    void close_links();
    void leave_before_exit();
    bool still_serving();
    void pump_browser();
    void pump_host();
    void pump_client();
    void pump_match();
    void send_all(net::MsgType type, const std::vector<std::uint8_t>& body, bool players_only);
    void follow_lobby();
    void follow_client();
    void enter_loading(const net::StartMsg& msg, int slot);
    void enter_match(const std::vector<net::StartStatus>& status);
    void host_frame(Link& link, const net::Frame& f);
    void client_frame(const net::Frame& f);
    bool take_turn(net::Turn t);
    void queue_command(net::NetCommandKind kind, std::vector<std::uint8_t> bytes);
    void submit(const net::NetCommand& c);
    void drop_player(int player);
    void release_link(Link& l);
    void link_lost(int player);
    void host_gone();
    double drop_time() const;
    bool alone_after_drop(int player);
    bool plays_on_alone(const NetGame& game) const;
    void open_turn_host(const std::vector<int>& players);
    void watch_players();
    void apply(NetGame& game, const net::Turn& t);
    void send_acks();
    void write_report(NetGame& game);
    bool match_live() const { return stage_ == NetStage::Playing && !decided_ && !lost_; }
    void add_chat(const std::vector<net::ChatLine>& lines, const net::LobbyState& state);
    std::int64_t wall_clock() const;

    NetSessionConfig cfg_;
    MapLookup lookup_;
    double now_ = 0.0;
    NetStage stage_ = NetStage::Idle;
    std::string message_;
    std::vector<std::string> chat_;

    std::unique_ptr<net::DiscoveryClient> browser_;
    std::unique_ptr<net::DiscoveryHost> beacon_;
    net::GameInfo beacon_info_;
    std::unique_ptr<omc::platform::TcpListener> listener_;
    std::unique_ptr<net::LobbyHost> lobby_host_;
    std::unique_ptr<net::LobbyClient> lobby_client_;
    std::map<std::int32_t, Link> links_;
    std::int32_t next_link_ = 1;
    std::unique_ptr<net::TcpLink> uplink_;
    core::Sha256Digest looked_up_{};
    bool map_reported_ = false;

    NetStart start_;
    std::vector<int> slot_player_;
    std::unique_ptr<net::TurnHost> turn_host_;
    std::unique_ptr<net::TurnClient> turns_;
    net::TurnConfig turn_cfg_;
    std::map<int, Watch> watch_;
    std::vector<int> present_;
    std::vector<int> standing_;
    std::vector<int> conceded_;
    bool plays_on_ = false;
    std::deque<net::NetCommand> unconfirmed_;
    std::uint32_t next_seq_ = 0;
    net::PauseBook stream_pauses_;
    net::PauseBook pauses_;
    bool decided_ = false;
    bool lost_ = false;
    bool desync_ = false;
    bool desync_sent_ = false;
    bool reported_ = false;
    std::string report_path_;
    net::DesyncNotice notice_;
    net::HashRing ring_;
    std::vector<net::SlotLag> lag_;
    double host_heard_ = 0.0;
    double next_lag_send_ = 0.0;
    bool lag_shown_ = false;
    double accum_ms_ = 0.0;
    double tick_ms_ = 0.0;
    bool leaving_ = false;
    double leave_end_ = 0.0;
};

}

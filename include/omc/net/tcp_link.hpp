#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "omc/net/wire.hpp"
#include "omc/platform/socket.hpp"

namespace omc::net {

struct LinkTimings {
    double keepalive_ms = 1000.0;
    double silence_ms = 5000.0;
    double hello_ms = 5000.0;
    double connect_ms = 5000.0;
    std::size_t max_out_bytes = std::size_t(1) << 20;
    std::size_t max_in_frames = 4096;
    int max_reads_per_pump = 16;
};

class TcpLink {
public:
    TcpLink(platform::TcpSocket socket, double now_ms, LinkTimings timings = {});

    void send(MsgType type, const std::vector<uint8_t>& body);
    void pump(double now_ms);
    bool take(Frame& out);
    void close(const std::string& reason);
    void set_silence_ms(double ms) { timings_.silence_ms = ms; }
    bool closed() const { return closed_; }
    bool connecting() const { return socket_.pending(); }
    bool greeted() const { return greeted_; }
    const std::string& reason() const { return reason_; }
    double rtt_ms() const { return rtt_ms_; }
    bool flushed() const { return out_.empty(); }
    uint64_t bytes_out() const { return bytes_out_; }

private:
    platform::TcpSocket socket_;
    LinkTimings timings_;
    FrameDecoder decoder_;
    std::vector<uint8_t> out_;
    std::deque<Frame> in_;
    double opened_ = 0.0;
    double connected_at_ = 0.0;
    double last_heard_ = 0.0;
    double last_ping_ = 0.0;
    double now_ = 0.0;
    uint32_t ping_nonce_ = 0;
    double rtt_ms_ = -1.0;
    bool closed_ = false;
    bool greeted_ = false;
    std::string reason_;
    uint64_t bytes_out_ = 0;
};

}

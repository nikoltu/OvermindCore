#include "omc/net/tcp_link.hpp"

#include <utility>

namespace omc::net {

TcpLink::TcpLink(platform::TcpSocket socket, double now_ms, LinkTimings timings)
    : socket_(std::move(socket)),
      timings_(timings),
      opened_(now_ms),
      connected_at_(now_ms),
      last_heard_(now_ms),
      last_ping_(now_ms),
      now_(now_ms) {
    if (!socket_.valid()) close("no connection");
}

void TcpLink::send(MsgType type, const std::vector<uint8_t>& body) {
    if (closed_) return;
    if (body.size() > kMaxFrameBody) {
        close("frame too large");
        return;
    }
    if (out_.size() + kFrameHeader + body.size() > timings_.max_out_bytes) {
        close("peer not reading");
        return;
    }
    encode_frame(type, body, out_);
}

void TcpLink::close(const std::string& reason) {
    if (closed_) return;
    closed_ = true;
    reason_ = reason;
    socket_.close();
}

void TcpLink::pump(double now_ms) {
    now_ = now_ms;
    if (closed_) return;
    if (socket_.pending()) {
        const int state = socket_.finish_connect(0);
        if (state < 0) {
            close("connect failed");
            return;
        }
        if (state == 0) {
            if (now_ms - opened_ > timings_.connect_ms) close("connect timeout");
            return;
        }
        connected_at_ = now_ms;
        last_heard_ = now_ms;
        last_ping_ = now_ms;
    }
    while (!out_.empty()) {
        const long n = socket_.send_some(out_.data(), out_.size());
        if (n < 0) {
            close("send failed");
            return;
        }
        if (n == 0) break;
        bytes_out_ += uint64_t(n);
        out_.erase(out_.begin(), out_.begin() + n);
    }
    uint8_t buf[16384];
    for (int reads = 0; reads < timings_.max_reads_per_pump; ++reads) {
        const long n = socket_.recv_some(buf, sizeof buf);
        if (n < 0) {
            close("connection closed");
            return;
        }
        if (n == 0) break;
        last_heard_ = now_ms;
        std::vector<Frame> frames;
        if (!decoder_.feed(buf, std::size_t(n), frames)) {
            close("bad frame");
            return;
        }
        for (Frame& f : frames) {
            if (f.type == MsgType::Ping) {
                send(MsgType::Pong, f.body);
                continue;
            }
            if (f.type == MsgType::Pong) {
                Ping p;
                if (decode_ping(f.body, p) && p.nonce == ping_nonce_)
                    rtt_ms_ = now_ms - double(p.time_us) / 1000.0;
                continue;
            }
            if (in_.size() >= timings_.max_in_frames) {
                close("too many frames");
                return;
            }
            greeted_ = true;
            in_.push_back(std::move(f));
        }
        if (closed_) return;
    }
    if (!greeted_ && now_ms - connected_at_ > timings_.hello_ms) {
        close("no hello");
        return;
    }
    if (now_ms - last_heard_ > timings_.silence_ms) {
        close("silent");
        return;
    }
    if (now_ms - last_ping_ >= timings_.keepalive_ms) {
        last_ping_ = now_ms;
        send(MsgType::Ping, encode_ping(Ping{++ping_nonce_, uint64_t(now_ms * 1000.0)}));
    }
}

bool TcpLink::take(Frame& out) {
    if (in_.empty()) return false;
    out = std::move(in_.front());
    in_.pop_front();
    return true;
}

}

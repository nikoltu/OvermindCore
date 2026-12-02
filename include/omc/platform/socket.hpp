#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace omc::platform {

bool socket_startup();

class TcpSocket {
public:
    TcpSocket() = default;
    explicit TcpSocket(intptr_t handle) : handle_(handle) {}
    ~TcpSocket() { close(); }
    TcpSocket(const TcpSocket&) = delete;
    TcpSocket& operator=(const TcpSocket&) = delete;
    TcpSocket(TcpSocket&& o) noexcept : handle_(o.handle_), pending_(o.pending_) {
        o.handle_ = kInvalid;
        o.pending_ = false;
    }
    TcpSocket& operator=(TcpSocket&& o) noexcept {
        if (this != &o) {
            close();
            handle_ = o.handle_;
            pending_ = o.pending_;
            o.handle_ = kInvalid;
            o.pending_ = false;
        }
        return *this;
    }

    static TcpSocket begin_connect(const std::string& address, uint16_t port);
    static TcpSocket connect_to(const std::string& address, uint16_t port, int timeout_ms);
    int finish_connect(int wait_ms = 0);

    bool valid() const { return handle_ != kInvalid; }
    bool pending() const { return pending_; }
    long send_some(const uint8_t* data, std::size_t len);
    long recv_some(uint8_t* data, std::size_t len);
    void close();

    static constexpr intptr_t kInvalid = -1;

private:
    intptr_t handle_ = kInvalid;
    bool pending_ = false;
};

class TcpListener {
public:
    TcpListener() = default;
    ~TcpListener() { close(); }
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    bool open(const std::string& address, uint16_t port);
    uint16_t port() const { return port_; }
    TcpSocket accept_one();
    void close();

private:
    intptr_t handle_ = TcpSocket::kInvalid;
    uint16_t port_ = 0;
};

}

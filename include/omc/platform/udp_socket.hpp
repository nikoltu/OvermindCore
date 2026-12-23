#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::platform {

struct UdpEndpoint {
    std::string address;
    uint16_t port = 0;

    bool operator==(const UdpEndpoint& o) const { return address == o.address && port == o.port; }
};

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    UdpSocket(UdpSocket&& o) noexcept : handle_(o.handle_), port_(o.port_) {
        o.handle_ = kInvalid;
        o.port_ = 0;
    }
    UdpSocket& operator=(UdpSocket&& o) noexcept {
        if (this != &o) {
            close();
            handle_ = o.handle_;
            port_ = o.port_;
            o.handle_ = kInvalid;
            o.port_ = 0;
        }
        return *this;
    }

    bool bind(const std::string& address, uint16_t port, bool shared);
    bool enable_broadcast(bool on);
    bool send_to(const UdpEndpoint& to, const uint8_t* data, std::size_t len);
    long recv_from(uint8_t* data, std::size_t len, UdpEndpoint& from);
    void close();

    bool valid() const { return handle_ != kInvalid; }
    uint16_t port() const { return port_; }

    static constexpr intptr_t kInvalid = -1;
    static constexpr int kMaxSkipped = 64;

private:
    intptr_t handle_ = kInvalid;
    uint16_t port_ = 0;
};

std::vector<std::string> ipv4_broadcast_addresses();

}

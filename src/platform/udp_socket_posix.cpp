#include "omc/platform/udp_socket.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace omc::platform {

namespace {

bool resolve(const std::string& address, uint16_t port, sockaddr_in& out) {
    out = sockaddr_in{};
    out.sin_family = AF_INET;
    out.sin_port = htons(port);
    if (address.empty()) {
        out.sin_addr.s_addr = htonl(INADDR_ANY);
        return true;
    }
    return inet_pton(AF_INET, address.c_str(), &out.sin_addr) == 1;
}

std::string text_of(const in_addr& a) {
    char buf[INET_ADDRSTRLEN] = {};
    return inet_ntop(AF_INET, &a, buf, sizeof buf) ? std::string(buf) : std::string();
}

uint32_t host_order(const sockaddr* a) {
    return ntohl(reinterpret_cast<const sockaddr_in*>(a)->sin_addr.s_addr);
}

}

bool UdpSocket::bind(const std::string& address, uint16_t port, bool shared) {
    close();
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return false;
    const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    fcntl(s, F_SETFD, fcntl(s, F_GETFD, 0) | FD_CLOEXEC);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    if (shared) {
        int on = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    }
    sockaddr_in bound{};
    socklen_t blen = sizeof bound;
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 ||
        getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen) != 0) {
        ::close(s);
        return false;
    }
    port_ = ntohs(bound.sin_port);
    handle_ = intptr_t{s};
    return true;
}

bool UdpSocket::enable_broadcast(bool on) {
    if (!valid()) return false;
    int v = on ? 1 : 0;
    return setsockopt(int(handle_), SOL_SOCKET, SO_BROADCAST, &v, sizeof v) == 0;
}

bool UdpSocket::send_to(const UdpEndpoint& to, const uint8_t* data, std::size_t len) {
    sockaddr_in addr;
    if (!valid() || to.address.empty() || !resolve(to.address, to.port, addr)) return false;
    ssize_t n;
    do {
        n = ::sendto(int(handle_), data, len, 0, reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
    } while (n < 0 && errno == EINTR);
    return n >= 0 && std::size_t(n) == len;
}

long UdpSocket::recv_from(uint8_t* data, std::size_t len, UdpEndpoint& from) {
    if (!valid()) return -1;
    for (int skipped = 0; skipped < kMaxSkipped; ++skipped) {
        sockaddr_in addr{};
        iovec part{data, len};
        msghdr msg{};
        msg.msg_name = &addr;
        msg.msg_namelen = sizeof addr;
        msg.msg_iov = &part;
        msg.msg_iovlen = 1;
        const ssize_t n = ::recvmsg(int(handle_), &msg, 0);
        if (n < 0) {
            if (errno == EINTR || errno == ECONNREFUSED) continue;
            return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
        }
        if (n == 0 || (msg.msg_flags & MSG_TRUNC)) continue;
        from.address = text_of(addr.sin_addr);
        from.port = ntohs(addr.sin_port);
        return long(n);
    }
    return 0;
}

void UdpSocket::close() {
    if (valid()) ::close(int(handle_));
    handle_ = kInvalid;
    port_ = 0;
}

std::vector<std::string> ipv4_broadcast_addresses() {
    std::vector<std::string> out;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    for (const ifaddrs* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask) continue;
        if (i->ifa_flags != 0 && (!(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_BROADCAST))) continue;
        const uint32_t ip = host_order(i->ifa_addr);
        const uint32_t mask = host_order(i->ifa_netmask);
        if ((ip >> 24) == 127 || mask >= 0xFFFFFFFEu) continue;
        in_addr b{};
        b.s_addr = htonl(ip | ~mask);
        if ((i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr && i->ifa_broadaddr->sa_family == AF_INET &&
            host_order(i->ifa_broadaddr) != 0)
            b.s_addr = htonl(host_order(i->ifa_broadaddr));
        const std::string text = text_of(b);
        if (!text.empty() && std::find(out.begin(), out.end(), text) == out.end()) out.push_back(text);
    }
    freeifaddrs(list);
    return out;
}

}

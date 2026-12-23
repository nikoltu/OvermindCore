#include "omc/platform/udp_socket.hpp"

#include <algorithm>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#include "omc/platform/socket.hpp"

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace omc::platform {

namespace {

SOCKET as_socket(intptr_t h) { return SOCKET(h); }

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

}

bool UdpSocket::bind(const std::string& address, uint16_t port, bool shared) {
    close();
    if (!socket_startup()) return false;
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return false;
    const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    BOOL on = TRUE;
    setsockopt(s, SOL_SOCKET, shared ? SO_REUSEADDR : SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on),
               sizeof on);
    BOOL report_reset = FALSE;
    DWORD done = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &report_reset, sizeof report_reset, nullptr, 0, &done, nullptr, nullptr);
    sockaddr_in bound{};
    int blen = sizeof bound;
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 ||
        getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen) != 0) {
        ::closesocket(s);
        return false;
    }
    port_ = ntohs(bound.sin_port);
    handle_ = intptr_t(s);
    return true;
}

bool UdpSocket::enable_broadcast(bool on) {
    if (!valid()) return false;
    BOOL v = on ? TRUE : FALSE;
    return setsockopt(as_socket(handle_), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&v), sizeof v) == 0;
}

bool UdpSocket::send_to(const UdpEndpoint& to, const uint8_t* data, std::size_t len) {
    sockaddr_in addr;
    if (!valid() || to.address.empty() || !resolve(to.address, to.port, addr)) return false;
    const int n = ::sendto(as_socket(handle_), reinterpret_cast<const char*>(data), int(len), 0,
                           reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
    return n >= 0 && std::size_t(n) == len;
}

long UdpSocket::recv_from(uint8_t* data, std::size_t len, UdpEndpoint& from) {
    if (!valid()) return -1;
    for (int skipped = 0; skipped < kMaxSkipped; ++skipped) {
        sockaddr_in addr{};
        int alen = sizeof addr;
        const int n = ::recvfrom(as_socket(handle_), reinterpret_cast<char*>(data), int(len), 0,
                                 reinterpret_cast<sockaddr*>(&addr), &alen);
        if (n < 0) {
            const int e = WSAGetLastError();
            if (e == WSAECONNRESET || e == WSAENETRESET || e == WSAEMSGSIZE) continue;
            return e == WSAEWOULDBLOCK ? 0 : -1;
        }
        if (n == 0) continue;
        from.address = text_of(addr.sin_addr);
        from.port = ntohs(addr.sin_port);
        return n;
    }
    return 0;
}

void UdpSocket::close() {
    if (valid()) ::closesocket(as_socket(handle_));
    handle_ = kInvalid;
    port_ = 0;
}

std::vector<std::string> ipv4_broadcast_addresses() {
    std::vector<std::string> out;
    if (!socket_startup()) return out;
    const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return out;
    std::vector<INTERFACE_INFO> list(32);
    DWORD bytes = 0;
    int r = SOCKET_ERROR;
    while (list.size() <= 1024) {
        r = WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, list.data(), DWORD(list.size() * sizeof(INTERFACE_INFO)),
                     &bytes, nullptr, nullptr);
        if (r == 0) break;
        const int e = WSAGetLastError();
        if (e != WSAEFAULT && e != WSAENOBUFS) break;
        list.resize(list.size() * 2);
    }
    ::closesocket(s);
    if (r != 0) return out;
    list.resize(bytes / sizeof(INTERFACE_INFO));
    for (const INTERFACE_INFO& i : list) {
        if (!(i.iiFlags & IFF_UP) || !(i.iiFlags & IFF_BROADCAST) || (i.iiFlags & IFF_LOOPBACK)) continue;
        if (i.iiAddress.Address.sa_family != AF_INET) continue;
        const uint32_t ip = ntohl(i.iiAddress.AddressIn.sin_addr.s_addr);
        const uint32_t mask = ntohl(i.iiNetmask.AddressIn.sin_addr.s_addr);
        if (ip == 0 || mask >= 0xFFFFFFFEu) continue;
        in_addr b{};
        b.s_addr = htonl(ip | ~mask);
        const std::string text = text_of(b);
        if (!text.empty() && std::find(out.begin(), out.end(), text) == out.end()) out.push_back(text);
    }
    return out;
}

}

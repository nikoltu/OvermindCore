#include "omc/platform/socket.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

namespace omc::platform {

namespace {

SOCKET as_socket(intptr_t h) { return SOCKET(h); }

void tune(SOCKET s) {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    BOOL on = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&on), sizeof on);
}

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

}

bool socket_startup() {
    static const bool ok = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}

TcpSocket TcpSocket::begin_connect(const std::string& address, uint16_t port) {
    if (!socket_startup()) return TcpSocket();
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return TcpSocket();
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return TcpSocket();
    tune(s);
    TcpSocket out{static_cast<intptr_t>(s)};
    if (::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0) return out;
    if (WSAGetLastError() != WSAEWOULDBLOCK) return TcpSocket();
    out.pending_ = true;
    return out;
}

int TcpSocket::finish_connect(int wait_ms) {
    if (!valid()) return -1;
    if (!pending_) return 1;
    const SOCKET s = as_socket(handle_);
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(s, &wr);
    FD_SET(s, &ex);
    const int ms = wait_ms < 0 ? 0 : wait_ms;
    timeval tv{ms / 1000, (ms % 1000) * 1000};
    const int r = ::select(0, nullptr, &wr, &ex, &tv);
    if (r == 0) return 0;
    if (r < 0 || FD_ISSET(s, &ex)) {
        close();
        return -1;
    }
    int err = 0;
    int len = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len);
    if (err != 0) {
        close();
        return -1;
    }
    pending_ = false;
    return 1;
}

TcpSocket TcpSocket::connect_to(const std::string& address, uint16_t port, int timeout_ms) {
    TcpSocket s = begin_connect(address, port);
    if (s.pending() && s.finish_connect(timeout_ms) != 1) return TcpSocket();
    return s;
}

long TcpSocket::send_some(const uint8_t* data, std::size_t len) {
    if (!valid()) return -1;
    if (pending_) return 0;
    const int n = ::send(as_socket(handle_), reinterpret_cast<const char*>(data), int(len), 0);
    if (n >= 0) return n;
    return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
}

long TcpSocket::recv_some(uint8_t* data, std::size_t len) {
    if (!valid()) return -1;
    if (pending_) return 0;
    const int n = ::recv(as_socket(handle_), reinterpret_cast<char*>(data), int(len), 0);
    if (n > 0) return n;
    if (n == 0) return -1;
    return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
}

void TcpSocket::close() {
    if (valid()) ::closesocket(as_socket(handle_));
    handle_ = kInvalid;
    pending_ = false;
}

bool TcpListener::open(const std::string& address, uint16_t port) {
    if (!socket_startup()) return false;
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return false;
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    BOOL excl = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&excl), sizeof excl);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 || ::listen(s, 8) != 0) {
        ::closesocket(s);
        return false;
    }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    sockaddr_in bound{};
    int blen = sizeof bound;
    getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen);
    port_ = ntohs(bound.sin_port);
    handle_ = intptr_t(s);
    return true;
}

TcpSocket TcpListener::accept_one() {
    if (handle_ == TcpSocket::kInvalid) return TcpSocket();
    SOCKET c = ::accept(as_socket(handle_), nullptr, nullptr);
    if (c == INVALID_SOCKET) return TcpSocket();
    tune(c);
    return TcpSocket(intptr_t(c));
}

void TcpListener::close() {
    if (handle_ != TcpSocket::kInvalid) ::closesocket(as_socket(handle_));
    handle_ = TcpSocket::kInvalid;
}

}

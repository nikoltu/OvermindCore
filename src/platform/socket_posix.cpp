#include "omc/platform/socket.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace omc::platform {

namespace {

void own_fd(int s) {
    fcntl(s, F_SETFD, fcntl(s, F_GETFD, 0) | FD_CLOEXEC);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
}

void tune(int s) {
    own_fd(s);
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
#ifdef SO_NOSIGPIPE
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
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

bool would_block() { return errno == EAGAIN || errno == EWOULDBLOCK; }

}

bool socket_startup() { return true; }

TcpSocket TcpSocket::begin_connect(const std::string& address, uint16_t port) {
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return TcpSocket();
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return TcpSocket();
    tune(s);
    TcpSocket out(intptr_t{s});
    if (::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0) return out;
    if (errno != EINPROGRESS && errno != EINTR) return TcpSocket();
    out.pending_ = true;
    return out;
}

int TcpSocket::finish_connect(int wait_ms) {
    if (!valid()) return -1;
    if (!pending_) return 1;
    const int s = int(handle_);
    pollfd pf{s, POLLOUT, 0};
    int r;
    do {
        r = ::poll(&pf, 1, wait_ms < 0 ? 0 : wait_ms);
    } while (r < 0 && errno == EINTR);
    if (r == 0) return 0;
    if (r < 0) {
        close();
        return -1;
    }
    int err = 0;
    socklen_t len = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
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
    ssize_t n;
    do {
#ifdef MSG_NOSIGNAL
        n = ::send(int(handle_), data, len, MSG_NOSIGNAL);
#else
        n = ::send(int(handle_), data, len, 0);
#endif
    } while (n < 0 && errno == EINTR);
    if (n >= 0) return long(n);
    return would_block() ? 0 : -1;
}

long TcpSocket::recv_some(uint8_t* data, std::size_t len) {
    if (!valid()) return -1;
    if (pending_) return 0;
    ssize_t n;
    do {
        n = ::recv(int(handle_), data, len, 0);
    } while (n < 0 && errno == EINTR);
    if (n > 0) return long(n);
    if (n == 0) return -1;
    return would_block() ? 0 : -1;
}

void TcpSocket::close() {
    if (valid()) ::close(int(handle_));
    handle_ = kInvalid;
    pending_ = false;
}

bool TcpListener::open(const std::string& address, uint16_t port) {
    sockaddr_in addr;
    if (!resolve(address, port, addr)) return false;
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return false;
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    own_fd(s);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 || ::listen(s, 8) != 0) {
        ::close(s);
        return false;
    }
    sockaddr_in bound{};
    socklen_t blen = sizeof bound;
    getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen);
    port_ = ntohs(bound.sin_port);
    handle_ = intptr_t{s};
    return true;
}

TcpSocket TcpListener::accept_one() {
    if (handle_ == TcpSocket::kInvalid) return TcpSocket();
    int c;
    do {
        c = ::accept(int(handle_), nullptr, nullptr);
    } while (c < 0 && errno == EINTR);
    if (c < 0) return TcpSocket();
    tune(c);
    return TcpSocket(intptr_t{c});
}

void TcpListener::close() {
    if (handle_ != TcpSocket::kInvalid) ::close(int(handle_));
    handle_ = TcpSocket::kInvalid;
}

}

// The sockets of Windows and of other systems, made alike. Include this first,
// and only in source files: the headers of the systems define a lot.
#pragma once
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <memory>

#include "util.h"

namespace mpx {

#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
inline const Handle kNone = INVALID_SOCKET;
inline void closeHandle(Handle h) { closesocket(h); }
inline bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
inline bool connecting() { return wouldBlock(); }
inline constexpr int kSendFlags = 0, kSendEnd = SD_SEND;
inline void startNetwork() {
    static const bool started = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0; // until the program ends
    }();
    (void)started;
}
#else
using Handle = int;
using Length = socklen_t;
inline const Handle kNone = -1;
inline void closeHandle(Handle h) { ::close(h); }
inline bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
inline bool connecting() { return errno == EINPROGRESS; }
inline constexpr int kSendFlags = MSG_NOSIGNAL, kSendEnd = SHUT_WR;
inline void startNetwork() {}
#endif

inline constexpr u32 kLocal = 0x7F000001; // this computer

inline sockaddr_in address(u32 ip, u16 port) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(port);
    return a;
}

// Never waits, and closes itself.
class Socket {
public:
    explicit Socket(int type) : tcp_(type == SOCK_STREAM) {
        startNetwork();
        adopt(::socket(AF_INET, type, 0));
    }
    struct Caller { Handle handle; }; // on some systems a handle is an int, too
    explicit Socket(Caller c) : tcp_(true) { adopt(c.handle); }
    ~Socket() {
        if (ok()) closeHandle(h_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    bool ok() const { return h_ != kNone; }
    void option(int level, int name) {
        const int on = 1;
        setsockopt(h_, level, name, reinterpret_cast<const char*>(&on), sizeof on);
    }
    bool bind(u32 ip, u16 port) {
#ifdef _WIN32
        option(SOL_SOCKET, SO_EXCLUSIVEADDRUSE);
#else
        if (tcp_) option(SOL_SOCKET, SO_REUSEADDR); // only skips the pause after an earlier use
#endif
        const sockaddr_in a = address(ip, port);
        return ::bind(h_, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
    }
    bool listen() { return ::listen(h_, 4) == 0; }
    std::unique_ptr<Socket> accept() {
        const Handle h = ::accept(h_, nullptr, nullptr);
        return h == kNone ? nullptr : std::make_unique<Socket>(Caller{h});
    }
    bool connect(u32 ip, u16 port) {
        const sockaddr_in a = address(ip, port);
        return ::connect(h_, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0 || connecting();
    }
    // 1 connected, 0 not yet, -1 failed
    int connected() {
        fd_set done, failed;
        FD_ZERO(&done);
        FD_ZERO(&failed);
        FD_SET(h_, &done);
        FD_SET(h_, &failed);
        timeval none = {};
        if (select(int(h_) + 1, nullptr, &done, &failed, &none) <= 0) return 0;
        int error = 0;
        Length n = sizeof error;
        getsockopt(h_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &n);
        return error || FD_ISSET(h_, &failed) ? -1 : 1;
    }
    // Bytes moved, 0 when the other side has ended, -1 nothing now, -2 broken
    int send(const u8* p, size_t n) { return result(int(::send(h_, reinterpret_cast<const char*>(p), int(n), kSendFlags))); }
    int receive(u8* p, size_t n) { return result(int(::recv(h_, reinterpret_cast<char*>(p), int(n), 0))); }
    void sendTo(const Bytes& b, u32 ip, u16 port) {
        const sockaddr_in a = address(ip, port);
        ::sendto(h_, reinterpret_cast<const char*>(b.data()), int(b.size()), kSendFlags, reinterpret_cast<const sockaddr*>(&a), sizeof a);
    }
    int receiveFrom(u8* p, size_t n, u32& ip, u16& port) {
        sockaddr_in a = {};
        Length size = sizeof a;
        const int got = result(int(::recvfrom(h_, reinterpret_cast<char*>(p), int(n), 0, reinterpret_cast<sockaddr*>(&a), &size)));
        ip = ntohl(a.sin_addr.s_addr), port = ntohs(a.sin_port);
        return got;
    }
    void end() { ::shutdown(h_, kSendEnd); }

private:
    void adopt(Handle h) {
        h_ = h;
        if (!ok()) return;
#ifdef _WIN32
        u_long on = 1;
        ioctlsocket(h_, FIONBIO, &on);
#else
        fcntl(h_, F_SETFL, fcntl(h_, F_GETFL) | O_NONBLOCK);
        fcntl(h_, F_SETFD, FD_CLOEXEC);
#endif
        if (tcp_) option(IPPROTO_TCP, TCP_NODELAY); // games send little and often
        else option(SOL_SOCKET, SO_BROADCAST);
    }
    static int result(int n) { return n >= 0 ? n : wouldBlock() ? -1 : -2; }
    Handle h_ = kNone;
    const bool tcp_;
};

} // namespace mpx

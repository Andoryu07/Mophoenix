#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "network.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <thread>

namespace mpx {

using std::chrono::milliseconds;

// ----------------------------------------------------------------- sockets

namespace {
#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
const Handle kNone = INVALID_SOCKET;
void closeHandle(Handle h) { closesocket(h); }
bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool connecting() { return wouldBlock(); }
constexpr int kSendFlags = 0, kSendEnd = SD_SEND;
void startNetwork() {
    static const bool started = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0; // until the program ends
    }();
    (void)started;
}
#else
using Handle = int;
using Length = socklen_t;
const Handle kNone = -1;
void closeHandle(Handle h) { ::close(h); }
bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool connecting() { return errno == EINPROGRESS; }
constexpr int kSendFlags = MSG_NOSIGNAL, kSendEnd = SHUT_WR;
void startNetwork() {}
#endif

constexpr u32 kLocal = 0x7F000001;
constexpr size_t kRoom = 1 << 16, kMostPlayers = 32, kNameLength = 40;
constexpr milliseconds kSearchEvery(700), kForgetAfter(3000), kGreeting(5000);

sockaddr_in address(u32 ip, u16 port) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(port);
    return a;
}

// Names come from outside: no control characters, and not too long.
std::string tidy(const std::string& s) {
    std::string out;
    for (u32 c : decodeUtf8(s)) {
        std::string next;
        if (c >= 32 && c != 127) appendUtf8(next, c);
        if (out.size() + next.size() > kNameLength) break;
        out += next;
    }
    return out;
}

// All messages start alike. Then follow names, each after its length.
enum Kind : u8 { Search = 1, Here = 2, Hello = 3 };
constexpr u8 kProtocol = 1;
constexpr size_t kHead = 6;
Bytes message(Kind kind) { return {'M', 'P', 'X', 'B', kProtocol, kind}; }
bool isMessage(const u8* p, size_t size, Kind kind) {
    const Bytes head = message(kind);
    return size >= kHead && std::equal(head.begin(), head.end(), p);
}
void add(Bytes& b, const std::string& s) {
    b.push_back(u8(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}
void add64(Bytes& b, u64 v) {
    for (int i = 0; i < 8; i++) b.push_back(u8(v >> (8 * i)));
}
u64 rd64(const u8* p) { return rd32(p) | u64(rd32(p + 4)) << 32; }
// Moves `at` behind the name; false when it is not all there.
bool take(const u8* p, size_t size, size_t& at, std::string& s) {
    if (at >= size || size - at - 1 < p[at]) return false;
    s = tidy(std::string(reinterpret_cast<const char*>(p) + at + 1, p[at]));
    at += 1u + p[at];
    return true;
}
} // namespace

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

std::vector<u32> Connection::neighbours(Reach reach) {
    std::vector<u32> v = {kLocal};
    if (reach == Reach::ThisComputer) return v;
    // Every network has its own address for "everyone here".
    v.push_back(0xFFFFFFFF);
    auto put = [&](u32 ip, u32 mask) {
        const u32 all = ip | ~mask;
        if (ip >> 24 != 127 && mask && ~mask > 1 && std::find(v.begin(), v.end(), all) == v.end()) v.push_back(all);
    };
#ifdef _WIN32
    startNetwork();
    ULONG size = 32768;
    std::vector<u64> buffer;
    IP_ADAPTER_ADDRESSES* list = nullptr;
    ULONG error = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && error == ERROR_BUFFER_OVERFLOW; i++) {
        buffer.resize(size / 8 + 1);
        list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        error = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, list, &size);
    }
    for (auto* a = error == NO_ERROR ? list : nullptr; a; a = a->Next)
        for (auto* u = a->OperStatus == IfOperStatusUp ? a->FirstUnicastAddress : nullptr; u; u = u->Next) {
            const int bits = u->OnLinkPrefixLength;
            put(ntohl(reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr), bits >= 1 && bits <= 32 ? ~0u << (32 - bits) : 0);
        }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return v;
    for (ifaddrs* a = list; a; a = a->ifa_next)
        if (a->ifa_addr && a->ifa_netmask && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP) && (a->ifa_flags & IFF_BROADCAST))
            put(ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr), ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr));
    freeifaddrs(list);
#endif
    return v;
}

std::string computerName() {
    startNetwork();
#ifdef _WIN32
    wchar_t w[256] = {};
    DWORD n = 255;
    std::string s;
    if (GetComputerNameExW(ComputerNameDnsHostname, w, &n)) {
        char b[1024];
        const int size = WideCharToMultiByte(CP_UTF8, 0, w, int(n), b, sizeof b, nullptr, nullptr);
        s.assign(b, size_t(std::max(size, 0)));
    }
#else
    char b[256] = {};
    gethostname(b, sizeof b - 1);
    std::string s = b;
#endif
    s = tidy(s.substr(0, s.find('.')));
    return s.empty() ? "Player" : s;
}

// -------------------------------------------------------------- connection

Connection::Connection(bool waits, Reach reach, std::string name, std::string game) : reach_(reach), name_(tidy(name)), game_(tidy(game)) {
    std::random_device random;
    id_ = meeting_ = u64(random()) << 32 | random();
    const u32 here = reach == Reach::ThisComputer ? kLocal : 0;
    if (!waits) {
        datagrams_ = std::make_unique<Socket>(SOCK_DGRAM);
        if (!datagrams_->ok() || !datagrams_->bind(here, 0)) {
            end("The network cannot be used.");
            return;
        }
        around_ = neighbours(reach);
        step_ = Step::Searching;
        return;
    }
    // Several copies may wait on one computer, each on its own port.
    for (u16 i = 0; i < kPorts; i++) {
        port_ = u16(kFirstPort + i);
        datagrams_ = std::make_unique<Socket>(SOCK_DGRAM);
        listener_ = std::make_unique<Socket>(SOCK_STREAM);
        if (datagrams_->ok() && listener_->ok() && datagrams_->bind(here, port_) && listener_->bind(here, port_) && listener_->listen()) {
            step_ = Step::Waiting;
            return;
        }
    }
    end("The network cannot be used.");
}

Connection::~Connection() { close(); }

void Connection::end(const std::string& problem) {
    step_ = Step::Closed;
    if (problem_.empty()) problem_ = problem;
    datagrams_.reset();
    listener_.reset();
    stream_.reset();
}

Bytes Connection::hello() const {
    Bytes b = message(Hello);
    add64(b, meeting_);
    add(b, name_);
    add(b, game_);
    return b;
}

// The port may belong to somebody new by now, so both name the meeting.
int Connection::readHello(std::string& name) {
    const size_t start = std::min(in_.size(), kHead);
    const Bytes head = message(Hello);
    if (!std::equal(in_.begin(), in_.begin() + ptrdiff_t(start), head.begin())) return -1;
    size_t at = kHead + 8;
    if (in_.size() < at) return 0;
    if (rd64(in_.data() + kHead) != meeting_) return -1;
    std::string game;
    if (!take(in_.data(), in_.size(), at, name) || !take(in_.data(), in_.size(), at, game)) return 0;
    in_.erase(in_.begin(), in_.begin() + ptrdiff_t(at));
    return 1;
}

void Connection::poll() {
    if (step_ == Step::Waiting) answerSearches(), welcome();
    if (step_ == Step::Searching) search();
    if (step_ == Step::Connecting) greet();
    if (step_ == Step::Open) transfer();
}

void Connection::answerSearches() {
    u8 b[512];
    for (int i = 0; i < 64; i++) {
        u32 ip = 0;
        u16 port = 0;
        const int n = datagrams_->receiveFrom(b, sizeof b, ip, port);
        if (n == -1) break;
        if (n != int(kHead + 8) || !isMessage(b, size_t(n), Search)) continue;
        Bytes reply = message(Here);
        reply.insert(reply.end(), b + kHead, b + kHead + 8); // whose question this answers
        add64(reply, id_);
        add(reply, name_);
        add(reply, game_);
        datagrams_->sendTo(reply, ip, port);
    }
}

void Connection::search() {
    const auto now = Clock::now();
    if (now >= nextSearch_) {
        nextSearch_ = now + kSearchEvery;
        Bytes question = message(Search);
        add64(question, id_);
        for (u32 ip : around_)
            for (u16 i = 0; i < kPorts; i++) datagrams_->sendTo(question, ip, u16(kFirstPort + i));
    }
    u8 b[512];
    for (int i = 0; i < 256; i++) {
        Found f;
        const int n = datagrams_->receiveFrom(b, sizeof b, f.address, f.port);
        if (n == -1) break;
        size_t at = kHead + 16;
        if (n < int(at) || !isMessage(b, size_t(n), Here) || rd64(b + kHead) != id_) continue;
        f.player.id = rd64(b + kHead + 8);
        if (!take(b, size_t(n), at, f.player.name) || !take(b, size_t(n), at, f.player.game)) continue;
        if (f.player.name.empty()) f.player.name = "Player";
        f.seen = now;
        auto known = std::find_if(found_.begin(), found_.end(), [&](const Found& o) { return o.player.id == f.player.id; });
        if (known != found_.end()) known->seen = now; // it may answer at several addresses
        else if (found_.size() < kMostPlayers) found_.push_back(f);
    }
    found_.erase(std::remove_if(found_.begin(), found_.end(), [&](const Found& f) { return now - f.seen > kForgetAfter; }), found_.end());
}

// The waiting side: the first caller that says hello properly is the partner.
void Connection::welcome() {
    if (!stream_) {
        stream_ = listener_->accept();
        if (!stream_) return;
        in_.clear();
        deadline_ = Clock::now() + kGreeting;
    }
    u8 b[256];
    int n = -1;
    while (in_.size() < 1024 && (n = stream_->receive(b, sizeof b)) > 0) in_.insert(in_.end(), b, b + n);
    std::string name;
    const int heard = readHello(name);
    if (heard == 1) {
        partner_ = name.empty() ? "Player" : name;
        out_ = hello();
        listener_.reset();
        datagrams_.reset();
        step_ = Step::Open;
    } else if (heard < 0 || n == 0 || n == -2 || in_.size() >= 1024 || Clock::now() > deadline_) {
        stream_.reset(); // someone else; go on waiting
    }
}

void Connection::join(u64 id) {
    std::lock_guard<std::mutex> g(lock_);
    if (step_ != Step::Searching) return;
    for (const Found& f : found_)
        if (f.player.id == id) {
            partner_ = f.player.name;
            meeting_ = id;
            datagrams_.reset();
            stream_ = std::make_unique<Socket>(SOCK_STREAM);
            deadline_ = Clock::now() + kGreeting;
            greeted_ = false;
            step_ = Step::Connecting;
            if (!stream_->ok() || !stream_->connect(f.address, f.port)) end(partner_ + " cannot be reached.");
            return;
        }
}

void Connection::greet() {
    const int state = greeted_ ? 1 : stream_->connected();
    if (state < 0 || Clock::now() > deadline_) return end(partner_ + " cannot be reached.");
    if (state == 0) return;
    if (!greeted_) out_ = hello(), greeted_ = true;
    transfer();
    if (step_ == Step::Closed && problem_.empty()) problem_ = partner_ + " is no longer waiting.";
    std::string name;
    const int heard = readHello(name);
    if (heard < 0) return end(partner_ + " cannot be reached.");
    if (heard == 0) return;
    if (step_ == Step::Connecting) step_ = Step::Open;
    problem_.clear();
}

void Connection::transfer() {
    bool ended = false;
    while (!out_.empty()) {
        const int n = stream_->send(out_.data(), out_.size());
        if (n == -2) ended = true;
        if (n <= 0) break;
        out_.erase(out_.begin(), out_.begin() + n);
    }
    u8 b[4096];
    while (in_.size() < kRoom) {
        const int n = stream_->receive(b, sizeof b);
        if (n == 0 || n == -2) ended = true;
        if (n <= 0) break;
        in_.insert(in_.end(), b, b + n);
    }
    if (!ended) return;
    left_ = step_ == Step::Open;
    end("");
}

Connection::Step Connection::step() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    return step_;
}

std::vector<Player> Connection::players() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    std::vector<Player> v;
    for (const Found& f : found_) v.push_back(f.player);
    return v;
}

std::string Connection::partner() const {
    std::lock_guard<std::mutex> g(lock_);
    return partner_;
}

std::string Connection::problem() const {
    std::lock_guard<std::mutex> g(lock_);
    return problem_;
}

bool Connection::left() const {
    std::lock_guard<std::mutex> g(lock_);
    return left_;
}

Link::State Connection::state() {
    const Step s = step();
    return s == Step::Open ? State::Open : s == Step::Closed ? State::Closed : State::Waiting;
}

size_t Connection::available() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    return step_ == Step::Open || step_ == Step::Closed ? in_.size() : 0;
}

size_t Connection::receive(u8* to, size_t most) {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    if (step_ != Step::Open && step_ != Step::Closed) return 0;
    const size_t n = std::min(most, in_.size());
    if (n) std::memcpy(to, in_.data(), n);
    in_.erase(in_.begin(), in_.begin() + ptrdiff_t(n));
    return n;
}

bool Connection::send(const u8* from, size_t size) {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    if (step_ != Step::Open) return true; // state() tells that it is over
    if (!out_.empty() && out_.size() + size > kRoom) return false;
    out_.insert(out_.end(), from, from + size);
    poll();
    return true;
}

void Connection::close() {
    std::lock_guard<std::mutex> g(lock_);
    if (step_ == Step::Open) {
        // Let the last words arrive: closing with unread data would cut them off.
        poll();
        bool ended = false;
        for (int i = 0; i < 20 && step_ == Step::Open; i++) {
            if (out_.empty() && !ended) stream_->end(), ended = true;
            in_.clear();
            transfer();
            if (step_ == Step::Open) std::this_thread::sleep_for(milliseconds(5));
        }
        left_ = false;
    }
    in_.clear();
    if (step_ != Step::Closed) end("");
}

} // namespace mpx

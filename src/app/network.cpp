#include "socket.h"
#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif

#include "network.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <thread>

namespace mpx {

using std::chrono::milliseconds;

// ---------------------------------------------------------------- messages

namespace {
constexpr size_t kRoom = 1 << 16, kMostPlayers = 32, kNameLength = 40;
constexpr milliseconds kSearchEvery(700), kForgetAfter(3000), kGreeting(5000);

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

Connection::Connection(bool waits, Reach reach, std::string name, std::string game, u64 id) : reach_(reach), name_(tidy(name)), game_(tidy(game)) {
    std::random_device random;
    id_ = meeting_ = id ? id : u64(random()) << 32 | random();
    if (waits) {
        open();
        return;
    }
    datagrams_ = std::make_unique<Socket>(SOCK_DGRAM);
    if (!datagrams_->ok() || !datagrams_->bind(reach == Reach::ThisComputer ? kLocal : 0, 0)) {
        end("The network cannot be used.");
        return;
    }
    around_ = neighbours(reach);
    step_ = Step::Searching;
}

Connection::Connection(Connection& before) : reach_(before.reach_), name_(before.name_), game_(before.game_), quiet_(true), more_(true) {
    std::lock_guard<std::mutex> g(before.lock_);
    id_ = meeting_ = before.id_;
    if (!before.listener_ || !before.datagrams_) {
        open();
        return;
    }
    listener_ = std::move(before.listener_);
    datagrams_ = std::move(before.datagrams_);
    port_ = before.port_;
    step_ = Step::Waiting;
}

void Connection::expectMore() {
    std::lock_guard<std::mutex> g(lock_);
    more_ = true;
}

void Connection::open() {
    const u32 here = reach_ == Reach::ThisComputer ? kLocal : 0;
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
        if (known != found_.end()) { // it may answer at several addresses, and move to another port
            known->seen = now;
            if (known->port != f.port) known->address = f.address, known->port = f.port;
        } else if (found_.size() < kMostPlayers) {
            found_.push_back(f);
        }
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
        if (!more_) listener_.reset(), datagrams_.reset();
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

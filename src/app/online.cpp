#include "socket.h"

#include "online.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <thread>

namespace mpx {

using std::chrono::milliseconds;

namespace {
constexpr size_t kRoom = 1 << 16, kLongestHead = 1 << 16, kLongestBody = 1 << 20, kMostDatagrams = 64, kLongestDatagram = 65507;
constexpr milliseconds kPatience(10000), kAnswerWithin(30000);

std::string lower(std::string s) {
    for (char& c : s) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    return s;
}
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
// The player has to be able to read where a game wants to go.
bool isHost(const std::string& s) {
    return !s.empty() && s.size() <= 100 && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
    });
}
bool readPort(const std::string& s, u16& port) {
    if (s.empty() || s.size() > 5 || s.find_first_not_of("0123456789") != std::string::npos) return false;
    const int n = std::atoi(s.c_str());
    port = u16(n);
    return n > 0 && n < 65536;
}
// "server" or "server:port"
bool readPlace(const std::string& s, std::string& host, u16& port) {
    const size_t colon = s.find(':');
    host = lower(s.substr(0, colon));
    return isHost(host) && (colon == std::string::npos || readPort(s.substr(colon + 1), port));
}
const char* const kMethods[] = {"GET", "POST", "PUT", "HEAD", "DELETE", "TRACE", "OPTIONS"};
} // namespace

// ----------------------------------------------------------------- servers

const char* const ServerList::kExample =
    "# Servers that take the place of others.\n"
    "#\n"
    "# The servers that online games were made for are gone. If you know one that\n"
    "# does the same, name both here: first the one the game asks for, then the\n"
    "# one to use. A port can follow the second.\n"
    "#\n"
    "# www.old-server.com = new-server.org\n"
    "# www.old-server.com = 192.168.0.10:8080\n";

ServerList::ServerList(const std::string& text) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        line = trim(line.substr(0, line.find('#')));
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string from = lower(trim(line.substr(0, eq)));
        Place to;
        if (isHost(from) && readPlace(trim(line.substr(eq + 1)), to.host, to.port)) places_[from] = to;
    }
}

const ServerList::Place* ServerList::find(const std::string& host) const {
    const auto it = places_.find(host);
    return it == places_.end() ? nullptr : &it->second;
}

// Asking for an address may take long and cannot be stopped, so it happens
// on a thread that needs nothing but this.
struct Online::Lookup {
    std::mutex lock;
    bool done = false;
    std::vector<u32> found;

    static std::shared_ptr<Lookup> start(const std::string& host) {
        startNetwork();
        auto l = std::make_shared<Lookup>();
        std::thread([l, host] {
            addrinfo wanted = {}, *list = nullptr;
            wanted.ai_family = AF_INET;
            wanted.ai_socktype = SOCK_STREAM;
            std::vector<u32> found;
            if (getaddrinfo(host.c_str(), nullptr, &wanted, &list) == 0) {
                for (addrinfo* a = list; a && found.size() < 8; a = a->ai_next)
                    if (a->ai_family == AF_INET) found.push_back(ntohl(reinterpret_cast<const sockaddr_in*>(a->ai_addr)->sin_addr.s_addr));
                freeaddrinfo(list);
            }
            std::lock_guard<std::mutex> g(l->lock);
            l->found = std::move(found);
            l->done = true;
        }).detach();
        return l;
    }
};

// -------------------------------------------------------------- connection

Online::Online(const OnlineRequest& request, const ServerList& servers, std::string version) : request_(request), version_(std::move(version)) {
    port_ = request.port;
    if (web()) {
        if (!readAddress(request.name)) return;
    } else {
        host_ = lower(trim(request.name));
        if (port_ == 0 || (!request.waits && !isHost(host_) && !(request.kind == OnlineRequest::Udp && host_.empty()))) {
            end("The game asked for a server that cannot exist");
            return;
        }
        if (request.waits) host_.clear();
    }
    if (host_.empty()) {
        place_ = ":" + std::to_string(port_);
        return;
    }
    if (const ServerList::Place* p = servers.find(host_)) {
        instead_ = host_;
        host_ = p->host;
        if (p->port) port_ = p->port;
    }
    place_ = host_ + (web() && port_ == 80 ? "" : ":" + std::to_string(port_));
}

Online::~Online() { close(); }

void Online::end(const std::string& problem) {
    step_ = Step::Closed;
    if (problem_.empty()) problem_ = problem;
    listener_.reset();
    socket_.reset();
    lookup_.reset();
}

bool Online::readAddress(const std::string& url) {
    std::string rest = trim(url);
    const size_t scheme = rest.find("://");
    if (scheme != std::string::npos && scheme < 12) {
        const std::string name = lower(rest.substr(0, scheme));
        if (name == "https") return end("Secure web addresses (https) do not work yet"), false;
        if (name != "http") return end("The game asked for an address of an unknown kind"), false;
        rest = rest.substr(scheme + 3);
    }
    rest = rest.substr(0, rest.find('#'));
    const size_t slash = rest.find_first_of("/?");
    port_ = 80;
    called_ = rest.substr(0, slash);
    if (!readPlace(called_, host_, port_)) return end("The game asked for a server that cannot exist"), false;
    path_ = slash == std::string::npos ? "/" : rest[slash] == '?' ? "/" + rest.substr(slash) : rest.substr(slash);
    // Nothing in it may end the line.
    std::string safe;
    for (char c : path_) {
        char b[4];
        if (u8(c) > 32 && u8(c) < 127) safe += c;
        else std::snprintf(b, sizeof b, "%%%02X", u8(c)), safe += b;
    }
    path_ = safe;
    return true;
}

void Online::allow() {
    std::lock_guard<std::mutex> g(lock_);
    if (step_ != Step::Asking) return;
    if (!host_.empty()) {
        lookup_ = Lookup::start(host_);
        step_ = Step::Looking;
        return;
    }
    const bool tcp = request_.kind == OnlineRequest::Tcp;
    auto s = std::make_unique<Socket>(tcp ? SOCK_STREAM : SOCK_DGRAM);
    if (!s->ok() || !s->bind(0, port_) || (tcp && !s->listen())) return end("Port " + std::to_string(port_) + " is in use on this computer");
    (tcp ? listener_ : socket_) = std::move(s);
    step_ = tcp ? Step::Waiting : Step::Open;
}

void Online::refuse() {
    std::lock_guard<std::mutex> g(lock_);
    if (step_ == Step::Asking) end("");
}

void Online::poll() {
    if (step_ == Step::Looking) look();
    if (step_ == Step::Connecting) {
        const int now = socket_->connected();
        if (now > 0) step_ = Step::Open;
        else if (now < 0 || Clock::now() > deadline_) connectNext();
    }
    if (step_ == Step::Waiting && (socket_ = listener_->accept())) {
        listener_.reset(); // one is enough
        step_ = Step::Open;
    }
    if (step_ == Step::Open) request_.kind == OnlineRequest::Udp ? collect() : transfer();
}

void Online::look() {
    {
        std::lock_guard<std::mutex> g(lookup_->lock);
        if (!lookup_->done) return;
        addresses_ = lookup_->found;
    }
    lookup_.reset();
    if (addresses_.empty()) return end(host_ + " was not found");
    if (request_.kind != OnlineRequest::Udp) return connectNext();
    socket_ = std::make_unique<Socket>(SOCK_DGRAM);
    if (!socket_->ok() || !socket_->bind(0, 0)) return end("The network cannot be used");
    to_ = addresses_[0], toPort_ = port_;
    step_ = Step::Open;
}

// A server may have several addresses.
void Online::connectNext() {
    while (next_ < addresses_.size()) {
        socket_ = std::make_unique<Socket>(SOCK_STREAM);
        deadline_ = Clock::now() + kPatience;
        step_ = Step::Connecting;
        if (socket_->ok() && socket_->connect(addresses_[next_++], port_)) return;
    }
    end(host_ + " does not answer");
}

void Online::transfer() {
    bool ended = false, moved = false;
    while (!out_.empty()) {
        const int n = socket_->send(out_.data(), out_.size());
        if (n == -2) ended = true;
        if (n <= 0) break;
        out_.erase(out_.begin(), out_.begin() + n);
        moved = true;
    }
    // An answer of unknown length is kept until it is all there, to tell its length.
    const size_t room = web() && code_ && !sized_ ? kLongestBody : kRoom;
    Bytes& to = web() ? raw_ : in_;
    u8 b[4096];
    while (in_.size() + raw_.size() < room) {
        const int n = socket_->receive(b, sizeof b);
        if (n == 0 || n == -2) ended = true;
        if (n <= 0) break;
        to.insert(to.end(), b, b + n);
        moved = true;
        if (web()) understand();
        if (step_ == Step::Closed) return;
    }
    if (web() && !raw_.empty()) understand();
    if (step_ == Step::Closed) return;
    if (ended) {
        if (web() && asked_ && !code_) return end(host_ + " gave no proper answer");
        if (web() && !asked_) return end(host_ + " does not answer");
        whole_ = true;
        return end("");
    }
    if (web() && asked_) {
        // A game that is slow to read is not the server's fault.
        if (moved || in_.size() + raw_.size() >= room) deadline_ = Clock::now() + kAnswerWithin;
        else if (Clock::now() > deadline_) end(host_ + " does not answer");
    }
}

// --------------------------------------------------------------- datagrams

void Online::collect() {
    static thread_local u8 b[65536];
    for (int i = 0; i < 256 && datagrams_.size() < kMostDatagrams; i++) {
        Datagram d;
        const int n = socket_->receiveFrom(b, sizeof b, d.address, d.port);
        if (n == -1) break;
        if (n <= 0) continue; // also when an earlier one could not be delivered
        if (!host_.empty() && d.address != to_ && std::find(addresses_.begin(), addresses_.end(), d.address) == addresses_.end()) continue;
        d.data.assign(b, b + n);
        datagrams_.push_back(std::move(d));
    }
}

void Online::sender(u32& address, u32& port) {
    std::lock_guard<std::mutex> g(lock_);
    address = from_, port = fromPort_;
}

// Only a game that was allowed to talk to anybody may choose.
void Online::aim(u32 address, u32 port) {
    std::lock_guard<std::mutex> g(lock_);
    if (host_.empty() && port < 65536) to_ = address, toPort_ = u16(port);
}

// ------------------------------------------------------------ web requests

void Online::setHeaders(const std::string& lines) {
    std::lock_guard<std::mutex> g(lock_);
    extra_.clear();
    std::istringstream in(lines);
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        const size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0 || std::any_of(line.begin(), line.end(), [](char c) { return u8(c) < 32 && c != '\t'; })) continue;
        // These say how the message is built, which is not up to the game.
        const std::string name = lower(trim(line.substr(0, colon)));
        if (name == "host" || name == "connection" || name == "content-length" || name == "transfer-encoding" || name == "expect" || name == "upgrade") continue;
        extra_ += line + "\r\n";
    }
}

void Online::ask() {
    if (!web() || asked_ || step_ != Step::Open) return;
    asked_ = true;
    std::string s = std::string(kMethods[request_.method]) + " " + path_ + " HTTP/1.1\r\nHost: " + called_ + "\r\nConnection: close\r\n" + extra_;
    if (("\r\n" + lower(s)).find("\r\nuser-agent:") == std::string::npos) s += "User-Agent: Mophoenix/" + version_ + "\r\n";
    if (!body_.empty() || request_.method == OnlineRequest::Post || request_.method == OnlineRequest::Put)
        s += "Content-Length: " + std::to_string(body_.size()) + "\r\n";
    s += "\r\n";
    out_.assign(s.begin(), s.end());
    out_.insert(out_.end(), body_.begin(), body_.end());
    body_.clear();
    deadline_ = Clock::now() + kAnswerWithin;
}

// True when the lines before the content were all there.
bool Online::readHead() {
    static const char kEnd[] = "\r\n\r\n";
    const auto at = std::search(raw_.begin(), raw_.end(), kEnd, kEnd + 4);
    if (at == raw_.end()) {
        if (raw_.size() > kLongestHead) end(host_ + " gave no proper answer");
        return false;
    }
    std::string head(raw_.begin(), at + 2);
    raw_.erase(raw_.begin(), at + 4);
    const size_t space = head.find(' ');
    const int code = head.compare(0, 5, "HTTP/") == 0 && space != std::string::npos ? std::atoi(head.c_str() + space + 1) : 0;
    if (code < 100 || code > 999) return end(host_ + " gave no proper answer"), false;
    if (code < 200) return !raw_.empty() && readHead(); // more follows
    head.erase(0, head.find('\n') + 1);
    std::istringstream in(head);
    for (std::string line; std::getline(in, line);) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string name = lower(trim(line.substr(0, colon))), value = lower(trim(line.substr(colon + 1)));
        if (name == "transfer-encoding" && value.find("chunked") != std::string::npos) chunked_ = true;
        if (name == "content-length" && !value.empty() && value.size() < 11 && value.find_first_not_of("0123456789") == std::string::npos)
            sized_ = true, length_ = std::strtoull(value.c_str(), nullptr, 10);
    }
    if (chunked_) sized_ = false, length_ = 0;
    if (length_ > 0x7FFFFFFF) return end(host_ + " gave no proper answer"), false;
    code_ = u32(code);
    answerHead_ = head;
    if (request_.method == OnlineRequest::Head || code == 204 || code == 304) whole_ = true;
    if (sized_ && length_ == 0) whole_ = true;
    return true;
}

void Online::keep(size_t n) {
    in_.insert(in_.end(), raw_.begin(), raw_.begin() + ptrdiff_t(n));
    raw_.erase(raw_.begin(), raw_.begin() + ptrdiff_t(n));
    total_ += n;
}

void Online::understand() {
    if (!code_ && !readHead()) return;
    if (whole_) return end("");
    if (!chunked_) {
        keep(sized_ ? size_t(std::min<u64>(raw_.size(), length_ - total_)) : raw_.size());
        whole_ = sized_ && total_ == length_;
        if (whole_) end("");
        return;
    }
    while (!raw_.empty()) {
        if (part_ == Part::Data) {
            const size_t n = size_t(std::min<u64>(raw_.size(), chunk_));
            keep(n);
            chunk_ -= n;
            if (!chunk_) part_ = Part::After;
            continue;
        }
        const auto line = std::find(raw_.begin(), raw_.end(), u8('\n'));
        if (line == raw_.end()) {
            if (raw_.size() > 1024) end(host_ + " gave no proper answer");
            return;
        }
        const std::string text = trim(std::string(raw_.begin(), line));
        raw_.erase(raw_.begin(), line + 1);
        if (part_ == Part::After) {
            part_ = Part::Size;
        } else if (part_ == Part::Last) {
            if (text.empty()) return whole_ = true, end("");
        } else {
            char* stop = nullptr;
            chunk_ = std::strtoull(text.c_str(), &stop, 16);
            if (stop == text.c_str() || text[0] == '-' || chunk_ > 0x7FFFFFFF) return end(host_ + " gave no proper answer");
            part_ = chunk_ ? Part::Data : Part::Last;
        }
    }
}

void Online::finish() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    ask();
    poll();
}

bool Online::answer(u32& code, u32& length) {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    if (!code_) return false;
    // Games make room for what they are told, so wait for the real length
    // unless there is no end in sight.
    if (!sized_ && !whole_ && step_ != Step::Closed && in_.size() + raw_.size() < kLongestBody) return false;
    code = code_;
    length = sized_ ? u32(length_) : step_ == Step::Closed ? u32(total_) : 0;
    return true;
}

std::string Online::headers() {
    std::lock_guard<std::mutex> g(lock_);
    return answerHead_;
}

// --------------------------------------------------------- as games see it

Online::Step Online::step() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    return step_;
}

std::string Online::problem() const {
    std::lock_guard<std::mutex> g(lock_);
    return problem_;
}

Link::State Online::state() {
    const Step s = step();
    return s == Step::Open ? State::Open : s == Step::Closed ? State::Closed : State::Waiting;
}

bool Online::writable() {
    std::lock_guard<std::mutex> g(lock_);
    return !asked_ && out_.size() < kRoom;
}

size_t Online::available() {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    // A game that looks for an answer has said what it wanted to.
    if (request_.noData || !body_.empty()) ask(), poll();
    return request_.kind == OnlineRequest::Udp ? datagrams_.size() : in_.size();
}

size_t Online::receive(u8* to, size_t most) {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    if (request_.kind == OnlineRequest::Udp) {
        if (datagrams_.empty()) return 0;
        const Datagram d = std::move(datagrams_.front());
        datagrams_.pop_front();
        from_ = d.address, fromPort_ = d.port;
        if (host_.empty() && !to_) to_ = from_, toPort_ = fromPort_; // answers go back by default
        const size_t n = std::min(most, d.data.size()); // the rest is lost, as always with datagrams
        if (n) std::memcpy(to, d.data.data(), n);
        return n;
    }
    const size_t n = std::min(most, in_.size());
    if (n) std::memcpy(to, in_.data(), n);
    in_.erase(in_.begin(), in_.begin() + ptrdiff_t(n));
    return n;
}

bool Online::send(const u8* from, size_t size) {
    std::lock_guard<std::mutex> g(lock_);
    poll();
    if (step_ != Step::Open) return true; // state() tells that it is over
    if (request_.kind == OnlineRequest::Udp) {
        if (to_ && toPort_ && size <= kLongestDatagram) socket_->sendTo(Bytes(from, from + size), to_, toPort_);
        return true;
    }
    if (web()) {
        if (!asked_ && body_.size() + size <= kLongestBody) body_.insert(body_.end(), from, from + size);
        return true;
    }
    if (!out_.empty() && out_.size() + size > kRoom) return false;
    out_.insert(out_.end(), from, from + size);
    poll();
    return true;
}

void Online::close() {
    std::lock_guard<std::mutex> g(lock_);
    if (step_ == Step::Open && request_.kind != OnlineRequest::Udp) {
        poll();
        // Some games send a score and never look at the answer.
        const bool blind = web() && !asked_ && (request_.noData || !body_.empty());
        if (blind) ask();
        // Let the last words arrive: closing with unread data would cut them off.
        bool ended = false;
        for (int i = 0; i < 20 && step_ == Step::Open && (!web() || blind || !out_.empty()); i++) {
            if (!web() && out_.empty() && !ended) socket_->end(), ended = true;
            in_.clear();
            transfer();
            if (step_ == Step::Open) std::this_thread::sleep_for(milliseconds(5));
        }
        problem_.clear();
    }
    in_.clear(), raw_.clear(), body_.clear(), datagrams_.clear();
    if (step_ != Step::Closed) end("");
}

} // namespace mpx

// A game's connection over the internet: TCP, UDP or a web request. Nothing
// is looked up, sent or opened before the player has allowed it.
#pragma once
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <mutex>

#include "link.h"

namespace mpx {

class Socket; // of the operating system

// The servers of the time are gone, and their addresses may belong to anybody
// today. This list names others that take their place, one in each line:
//   www.old-server.com = new-server.org
//   www.old-server.com = 192.168.0.10:8080
class ServerList {
public:
    struct Place {
        std::string host;
        u16 port = 0; // 0: as the game says
    };
    ServerList() = default;
    explicit ServerList(const std::string& text);
    const Place* find(const std::string& host) const;
    static const char* const kExample; // a new list, with an explanation

private:
    std::map<std::string, Place> places_;
};

class Online final : public Link {
public:
    enum class Step { Asking, Looking, Connecting, Waiting, Open, Closed };

    Online(const OnlineRequest& request, const ServerList& servers, std::string version);
    ~Online() override;

    // These may be called from any thread. Each also moves things along.
    Step step();
    void allow();
    void refuse();
    std::string problem() const; // why it did not work, if it did not

    // Never change. The place is where it really goes, like "server.com:80".
    const std::string& place() const { return place_; }
    const std::string& instead() const { return instead_; } // of this one, when the list says so
    bool waits() const { return request_.waits; }
    u16 port() const { return port_; }

    State state() override;
    size_t available() override;
    size_t receive(u8* to, size_t most) override;
    bool send(const u8* from, size_t size) override;
    void close() override;
    bool writable() override;
    void sender(u32& address, u32& port) override;
    void aim(u32 address, u32 port) override;
    void setHeaders(const std::string& lines) override;
    void finish() override;
    bool answer(u32& code, u32& length) override;
    std::string headers() override;

private:
    using Clock = std::chrono::steady_clock;
    struct Lookup;
    struct Datagram {
        u32 address;
        u16 port;
        Bytes data;
    };
    bool readAddress(const std::string& url);
    void poll();
    void look();
    void connectNext();
    void transfer();
    void collect();
    void ask();
    void understand();
    bool readHead();
    void keep(size_t n);
    void end(const std::string& problem);
    bool web() const { return request_.kind == OnlineRequest::Web; }

    mutable std::mutex lock_;
    const OnlineRequest request_;
    const std::string version_;
    std::string host_, place_, instead_, problem_;
    u16 port_ = 0;
    Step step_ = Step::Asking;
    std::shared_ptr<Lookup> lookup_;
    std::vector<u32> addresses_;
    size_t next_ = 0;
    std::unique_ptr<Socket> listener_, socket_;
    Clock::time_point deadline_{};
    Bytes in_, out_;

    // Datagrams
    std::deque<Datagram> datagrams_;
    u32 from_ = 0, to_ = 0;
    u16 fromPort_ = 0, toPort_ = 0;

    // Web requests
    std::string called_, path_, extra_, answerHead_; // called_: the server as the game knows it
    Bytes body_, raw_;
    bool asked_ = false, whole_ = false, chunked_ = false, sized_ = false;
    u32 code_ = 0;
    u64 length_ = 0, total_ = 0; // announced, and arrived so far
    u64 chunk_ = 0;
    enum class Part { Size, Data, After, Last } part_ = Part::Size;
};

} // namespace mpx

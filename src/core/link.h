// A connection to another phone or a server, as games see it. No call ever waits.
#pragma once
#include "util.h"

namespace mpx {

// What a game wants to reach over the internet
struct OnlineRequest {
    enum Kind { Tcp, Udp, Web } kind = Tcp;
    std::string name;   // a server, or an address like http://...; may be empty when waiting
    bool waits = false; // for others who connect to this phone
    u16 port = 0;       // not for the web
    // For the web
    enum Method { Get, Post, Put, Head, Delete, Trace, Options } method = Get;
    bool noData = false; // the game sends nothing but the request
};

struct Link {
    virtual ~Link() = default;
    enum class State { Waiting, Open, Closed };
    virtual State state() = 0;
    // What has arrived can still be read after the connection was closed.
    virtual size_t available() = 0;
    virtual size_t receive(u8* to, size_t most) = 0;
    virtual bool send(const u8* from, size_t size) = 0; // false: no room now, try again
    virtual void close() = 0;
    virtual bool writable() { return true; }
    virtual bool refused() { return false; } // what was sent last did not get through
    virtual void expectMore() {} // others may follow the first one who comes

    // Datagrams: where the last one that was read came from, and where the next one goes
    virtual void sender(u32& address, u32& port) { address = port = 0; }
    virtual void aim(u32 address, u32 port) {}

    // Web requests
    virtual void setHeaders(const std::string& lines) {}
    virtual void finish() {} // all is said, now the answer is wanted
    virtual bool answer(u32& code, u32& length) { return false; } // false: not there yet
    virtual std::string headers() { return {}; } // of the answer
};

} // namespace mpx

// A connection to another phone, as games see it. No call ever waits.
#pragma once
#include "util.h"

namespace mpx {

struct Link {
    virtual ~Link() = default;
    enum class State { Waiting, Open, Closed };
    virtual State state() = 0;
    // What has arrived can still be read after the connection was closed.
    virtual size_t available() = 0;
    virtual size_t receive(u8* to, size_t most) = 0;
    virtual bool send(const u8* from, size_t size) = 0; // false: no room now, try again
    virtual void close() = 0;
};

} // namespace mpx

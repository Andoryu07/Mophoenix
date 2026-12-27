// Several phones at once, as one stream: the phone that waits talks to up to
// seven others, each with a number of its own.
//
// Nothing describes how phones did this. Known are the number of the stream
// type, two structures (an id; an id and a command) and the names of two
// signals, "connect" and "disconnect". The rest is what follows from them and
// from the way that streams between two phones work.
#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include "link.h"

namespace mpx {

class Crowd final : public Link {
public:
    // Makes a link to one phone. One that waits can go on in the place of
    // another, which has just found its partner.
    using Make = std::function<std::shared_ptr<Link>(bool waits, Link* before)>;
    enum Sign : u32 { Joined = 1, Left = 2 };
    static constexpr s32 kEverybody = -1, kHost = 0; // guests are 1 to 7
    static constexpr size_t kMost = 7;

    Crowd(bool waits, Make make);

    State state() override; // open from the first partner until the last has left
    size_t available() override;
    size_t receive(u8* to, size_t most) override; // from one phone at a time
    bool send(const u8* from, size_t size) override;
    bool writable() override;
    void close() override;

    u32 signs(); // what has happened since the last time
    bool news(s32& id, u32& sign); // the same one by one; false: nothing
    s32 from() const { return from_; }
    bool aim(s32 id); // for the next things to send; false: nobody has this number
    void dismiss(s32 id);

private:
    struct Phone {
        s32 id;
        std::shared_ptr<Link> link;
        Bytes waiting; // to be sent
    };
    struct News {
        s32 id;
        u32 sign;
    };
    void poll();
    void welcome();
    void tell(s32 id, Sign sign);
    void flush(Phone& p);

    const bool waits_;
    const Make make_;
    std::shared_ptr<Link> door_; // the link that has no partner yet
    std::vector<Phone> phones_;
    std::deque<News> news_;
    u32 signs_ = 0;
    size_t turn_ = 0;
    s32 from_ = kEverybody, to_ = kEverybody;
    bool met_ = false, full_ = false;
};

} // namespace mpx

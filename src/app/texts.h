// The text messages of a game. None ever leaves this computer by itself: the
// player sees what the game wants to send and says how that went. A message
// can be copied and given to the same game somewhere else.
#pragma once
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <set>

#include "link.h"

namespace mpx {

class Texts {
public:
    Texts();
    ~Texts();

    // For the game. Every message starts with the mark, by which phones knew
    // for which game it was. The game itself does not see it.
    std::shared_ptr<Link> open(const std::string& number, const std::string& mark, bool reads);

    // For the player, from any thread
    struct Message {
        std::string number, text; // to look at
        std::string copy;         // the same with nothing lost, for give()
    };
    bool asking(Message& m) const; // the game wants to send this and waits
    void answer(bool sent);
    int hungry() const; // for how many milliseconds the game has waited for a message; 0 if it does not
    void stopWaiting();
    bool listens() const; // has the game looked for messages at all?
    bool give(const std::string& copied); // false: not a message for this game

private:
    class Line;
    struct Desk;
    std::shared_ptr<Desk> desk_; // lines may outlive this
};

// Bytes as text that survives copying, and back
std::string readable(const Bytes& b);
Bytes unreadable(const std::string& s);

} // namespace mpx

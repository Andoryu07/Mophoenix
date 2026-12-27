// Two players: carries a game's Bluetooth or infrared connection over the
// local network, or between two windows on one computer. One side waits, the
// other looks around and picks it from a list. Nothing listens unless a game
// is waiting for a player.
#pragma once
#include <chrono>
#include <memory>
#include <mutex>
#include <string>

#include "link.h"

namespace mpx {

class Socket; // of the operating system

struct Player {
    u64 id = 0;
    std::string name, game;
};

class Connection final : public Link {
public:
    enum class Reach { Network, ThisComputer };
    enum class Step { Waiting, Searching, Connecting, Open, Closed };

    // Several that wait for the same player have the same id; 0 makes one up.
    Connection(bool waits, Reach reach, std::string name, std::string game, u64 id = 0);
    explicit Connection(Connection& before); // goes on waiting at the same place
    ~Connection() override;

    // These may be called from any thread. Each also moves things along.
    Step step();
    std::vector<Player> players(); // found so far
    void join(u64 id);
    std::string partner() const;
    std::string problem() const; // why it did not work, if it did not
    bool left() const;           // the other side ended an open connection
    bool quiet() const { return quiet_; } // waits while the game goes on

    State state() override;
    size_t available() override;
    size_t receive(u8* to, size_t most) override;
    bool send(const u8* from, size_t size) override;
    void close() override;
    void expectMore() override;

    static constexpr u16 kFirstPort = 47210, kPorts = 8;
    // Where to ask for players, as numbers like 0x7F000001.
    static std::vector<u32> neighbours(Reach reach);

private:
    using Clock = std::chrono::steady_clock;
    struct Found {
        Player player;
        u32 address;
        u16 port;
        Clock::time_point seen;
    };
    void poll();
    void answerSearches();
    void search();
    void welcome();
    void greet();
    void transfer();
    void open();
    void end(const std::string& problem);
    Bytes hello() const;
    int readHello(std::string& name); // 1 done, 0 not all there yet, -1 something else

    mutable std::mutex lock_;
    const Reach reach_;
    const std::string name_, game_;
    const bool quiet_ = false;
    bool more_ = false;
    u64 id_ = 0; // of this waiting player, or of this search
    u64 meeting_ = 0; // the waiting player's id, on both sides
    Step step_ = Step::Closed;
    std::unique_ptr<Socket> datagrams_, listener_, stream_;
    bool greeted_ = false, left_ = false;
    u16 port_ = 0;
    Clock::time_point nextSearch_{}, deadline_{};
    std::vector<u32> around_;
    std::vector<Found> found_;
    std::string partner_, problem_;
    Bytes in_, out_;
};

// What other players see
std::string computerName();

} // namespace mpx

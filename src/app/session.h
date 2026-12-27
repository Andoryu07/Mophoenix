// A running game: the emulator on its own thread, paced to real time.
#pragma once
#include <atomic>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "library.h"
#include "machine.h"
#include "network.h"
#include "online.h"
#include "texts.h"

namespace mpx {

class Session {
public:
    struct Options {
        int device = 2;
        int maxFps = 30;
        Connection::Reach reach = Connection::Reach::Network; // where to find a second player
        std::string playerName;
        bool online = false; // may the game ask for connections over the internet?
        ServerList servers;
        std::string version;
        std::function<void()> changed;    // new picture or state; called from the game thread
        std::function<void(int)> vibrate;
        std::function<void(const std::string&)> log;
    };

    // Throws Error when the game cannot be loaded.
    Session(const Library& library, const Game& game, Options options);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    enum class Status { Running, Ended, Failed };
    Status status() const { return status_; }
    std::string error() const;
    std::string report(); // about this game, for when it does not work

    const Game& game() const { return game_; }
    Picture picture() const;
    void setInput(const Input& in);
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    void setFast(bool fast) { fast_ = fast; }
    bool fast() const { return fast_; }
    void setMaxFps(int fps) { maxFps_ = fps; }
    Audio& audio() { return machine_->audio(); }
    // To other players, in the order the game asked for them, until forgotten
    std::vector<std::shared_ptr<Connection>> connections() const;
    void forget(const std::shared_ptr<Connection>& c);
    // Over the internet. An answer counts for this server until the game is left.
    std::shared_ptr<Online> onlineIn(std::initializer_list<Online::Step> steps) const; // null if none
    void answerOnline(const std::string& place, bool allowed);
    std::string onlineProblem(); // each only once
    Texts& texts() { return texts_; }

    bool hasState() const { return fileExists(stateFile_); }
    void saveState(); // both throw Error
    void loadState();

private:
    void loop();
    void publish();

    const Game game_;
    const std::string stateFile_;
    Options options_;
    std::mutex machineLock_; // guards the machine and what it has said
    std::deque<std::string> said_;
    std::unique_ptr<Machine> machine_;
    std::atomic<u32> clock_{0};
    Texts texts_;

    mutable std::mutex shared_; // guards the fields up to refused_
    Picture picture_;
    Input input_, pressed_; // now, and recently
    u32 pressedAt_ = 0;
    std::string error_;
    std::vector<std::shared_ptr<Connection>> connections_;
    u64 hostId_ = 0; // of this game while it waits for others
    std::vector<std::shared_ptr<Online>> online_;
    std::set<std::string> allowed_, refused_;

    std::atomic<Status> status_{Status::Running};
    std::atomic<bool> quit_{false}, paused_{false}, fast_{false};
    std::atomic<int> maxFps_;
    std::thread thread_;
};

} // namespace mpx

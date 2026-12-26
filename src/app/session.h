// A running game: the emulator on its own thread, paced to real time.
#pragma once
#include <atomic>
#include <mutex>
#include <thread>

#include "library.h"
#include "machine.h"
#include "network.h"

namespace mpx {

class Session {
public:
    struct Options {
        int device = 2;
        int maxFps = 30;
        Connection::Reach reach = Connection::Reach::Network; // where to find a second player
        std::string playerName;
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

    const Game& game() const { return game_; }
    Picture picture() const;
    void setInput(const Input& in);
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    void setFast(bool fast) { fast_ = fast; }
    bool fast() const { return fast_; }
    void setMaxFps(int fps) { maxFps_ = fps; }
    Audio& audio() { return machine_->audio(); }
    // To the second player; null until the game asks for one.
    std::shared_ptr<Connection> connection() const;

    bool hasState() const { return fileExists(stateFile_); }
    void saveState(); // both throw Error
    void loadState();

private:
    void loop();
    void publish();

    const Game game_;
    const std::string stateFile_;
    Options options_;
    std::unique_ptr<Machine> machine_;
    std::mutex machineLock_;
    std::atomic<u32> clock_{0};

    mutable std::mutex shared_; // guards the fields up to connection_
    Picture picture_;
    Input input_, pressed_; // now, and recently
    u32 pressedAt_ = 0;
    std::string error_;
    std::shared_ptr<Connection> connection_;

    std::atomic<Status> status_{Status::Running};
    std::atomic<bool> quit_{false}, paused_{false}, fast_{false};
    std::atomic<int> maxFps_;
    std::thread thread_;
};

} // namespace mpx

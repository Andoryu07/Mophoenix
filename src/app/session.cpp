#include "session.h"

#include "report.h"

#include <algorithm>
#include <chrono>
#include <random>

namespace mpx {

using Clock = std::chrono::steady_clock;
using std::chrono::duration;
using std::chrono::milliseconds;

static constexpr int kFastSpeed = 4;
static constexpr u32 kShortestTap = 80; // milliseconds

Session::Session(const Library& library, const Game& game, Options options)
    : game_(game), stateFile_(library.stateFile(game)), options_(std::move(options)), maxFps_(options_.maxFps) {
    Bytes file;
    if (!readFile(game.path, file)) throw Error("The game file cannot be read. Was it moved or deleted?");
    auto exe = std::make_shared<Executable>(std::move(file));
    MachineConfig c;
    c.device = clampv(options_.device, 0, int(kDevices.size()) - 1);
    c.saveDir = library.saveDir(game);
    c.gameDir = library.gamesDir();
    c.clock = [this] { return clock_.load(); };
    c.vibrate = options_.vibrate;
    c.log = [this](const std::string& s) {
        said_.push_back(std::to_string(clock_ / 1000) + " s: " + s.substr(0, 300));
        if (said_.size() > 200) said_.pop_front();
        if (options_.log) options_.log(s);
    };
    std::random_device random;
    hostId_ = u64(random()) << 32 | random() | 1;
    c.link = [this](bool waits, Link* before) {
        auto* old = dynamic_cast<Connection*>(before);
        auto made = old ? std::make_shared<Connection>(*old)
                        : std::make_shared<Connection>(waits, options_.reach, options_.playerName, game_.title, waits ? hostId_ : 0);
        std::lock_guard<std::mutex> g(shared_);
        connections_.push_back(made);
        return made;
    };
    if (options_.online)
        c.online = [this](const OnlineRequest& r) {
            auto made = std::make_shared<Online>(r, options_.servers, options_.version);
            std::lock_guard<std::mutex> g(shared_);
            if (allowed_.count(made->place())) made->allow();
            if (refused_.count(made->place())) made->refuse();
            online_.push_back(made);
            return made;
        };
    c.texts = [this](const std::string& number, const std::string& mark, bool reads) { return texts_.open(number, mark, reads); };
    makeDirs(c.saveDir);
    machine_ = std::make_unique<Machine>(exe, c);
    publish();
    thread_ = std::thread([this] { loop(); });
}

Session::~Session() {
    quit_ = true;
    thread_.join();
}

std::string Session::error() const {
    std::lock_guard<std::mutex> g(shared_);
    return error_;
}

std::string Session::report() {
    std::lock_guard<std::mutex> g(machineLock_);
    static const char* const names[] = {"running", "ended", "stopped working"};
    std::string s = std::string("State: ") + names[int(status_.load())] + " after " + std::to_string(clock_ / 1000) + " s\n";
    if (const std::string e = error(); !e.empty()) s += "Error: " + e + "\n";
    s += describe(game_, *machine_) + "Speed limit: " + std::to_string(maxFps_) + " fps\n\nWhat happened:\n";
    for (const std::string& line : said_) s += line + "\n";
    return s + (said_.empty() ? "nothing special\n" : "");
}

std::vector<std::shared_ptr<Connection>> Session::connections() const {
    std::lock_guard<std::mutex> g(shared_);
    return connections_;
}

void Session::forget(const std::shared_ptr<Connection>& c) {
    std::lock_guard<std::mutex> g(shared_);
    connections_.erase(std::remove(connections_.begin(), connections_.end(), c), connections_.end());
}

std::shared_ptr<Online> Session::onlineIn(std::initializer_list<Online::Step> steps) const {
    std::lock_guard<std::mutex> g(shared_);
    for (const auto& o : online_)
        if (std::find(steps.begin(), steps.end(), o->step()) != steps.end()) return o;
    return nullptr;
}

void Session::answerOnline(const std::string& place, bool allowed) {
    std::lock_guard<std::mutex> g(shared_);
    (allowed ? allowed_ : refused_).insert(place);
    for (const auto& o : online_)
        if (o->place() == place) allowed ? o->allow() : o->refuse();
}

std::string Session::onlineProblem() {
    std::lock_guard<std::mutex> g(shared_);
    std::string s;
    for (auto it = online_.begin(); it != online_.end();) {
        const bool over = (*it)->step() == Online::Step::Closed;
        if (over && s.empty()) s = (*it)->problem();
        it = over ? online_.erase(it) : it + 1;
    }
    return s;
}

Picture Session::picture() const {
    std::lock_guard<std::mutex> g(shared_);
    return picture_;
}

void Session::publish() {
    std::lock_guard<std::mutex> g(shared_);
    picture_.width = machine_->screen().width;
    picture_.height = machine_->screen().height;
    picture_.pixels = machine_->frame();
}

void Session::setInput(const Input& in) {
    std::lock_guard<std::mutex> g(shared_);
    // Stretch short taps so that games see them even at a low frame rate.
    if (in.buttons & ~input_.buttons || !std::includes(input_.keys.begin(), input_.keys.end(), in.keys.begin(), in.keys.end())) pressedAt_ = clock_;
    pressed_.buttons |= in.buttons;
    pressed_.keys.insert(in.keys.begin(), in.keys.end());
    input_ = in;
}

void Session::setPaused(bool paused) {
    if (paused) { // time stands still, so a tap would last until the game goes on
        std::lock_guard<std::mutex> g(shared_);
        pressed_ = {};
    }
    paused_ = paused;
    audio().setPaused(paused);
}

void Session::saveState() {
    std::lock_guard<std::mutex> g(machineLock_);
    if (status_ != Status::Running) throw Error("The game is not running.");
    Bytes b = machine_->saveState();
    if (!writeFile(stateFile_, b.data(), b.size())) throw Error("The state could not be written to disk.");
}

void Session::loadState() {
    Bytes b;
    if (!readFile(stateFile_, b)) throw Error("There is no saved state for this game yet.");
    std::lock_guard<std::mutex> g(machineLock_);
    if (status_ == Status::Failed) throw Error("The game has stopped. Start it again first.");
    machine_->loadState(b);
    status_ = Status::Running;
    publish();
    if (options_.changed) options_.changed();
}

void Session::loop() {
    auto last = Clock::now(), lastFrame = last;
    double emulated = 0;
    while (!quit_) {
        const auto now = Clock::now();
        // After the computer slept, the game should not see hours go by.
        const double passed = std::min(duration<double, std::milli>(now - last).count(), 100.0);
        last = now;
        if (paused_ || status_ != Status::Running) {
            std::this_thread::sleep_for(milliseconds(10));
            continue;
        }
        const int speed = fast_ ? kFastSpeed : 1;
        emulated += passed * speed;
        clock_ = u32(s64(emulated));

        Machine::Stop stop = Machine::Stop::Slice;
        try {
            std::lock_guard<std::mutex> g(machineLock_);
            {
                std::lock_guard<std::mutex> s(shared_);
                if (clock_ - pressedAt_ > kShortestTap) pressed_ = {};
                Input in = input_;
                in.buttons |= pressed_.buttons;
                in.keys.insert(pressed_.keys.begin(), pressed_.keys.end());
                machine_->setInput(in);
            }
            stop = machine_->run(100000);
            if (stop == Machine::Stop::Ended) {
                machine_->flushSaves();
                status_ = Status::Ended;
            }
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> s(shared_);
            error_ = e.what();
            status_ = Status::Failed;
        }
        if (stop == Machine::Stop::Frame) publish();
        if (options_.changed && (stop == Machine::Stop::Frame || status_ != Status::Running)) options_.changed();

        if (stop == Machine::Stop::Frame) {
            const auto interval = duration<double, std::milli>(1000.0 / (maxFps_ * speed));
            const auto due = lastFrame + std::chrono::duration_cast<Clock::duration>(interval);
            const auto current = Clock::now();
            if (due > current) {
                std::this_thread::sleep_until(due);
                lastFrame = due;
            } else {
                lastFrame = current;
            }
        } else {
            std::this_thread::sleep_for(milliseconds(1));
        }
    }
}

} // namespace mpx

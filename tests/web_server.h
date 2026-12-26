// A small server for the tests. It only listens on this computer.
#pragma once
#include "socket.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <random>
#include <thread>

namespace mpx {

// Sleeping takes many milliseconds on some systems, so not right away.
class Nap {
public:
    void operator()() {
        if (std::chrono::steady_clock::now() - start_ < std::chrono::milliseconds(4)) std::this_thread::yield();
        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

private:
    const std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

inline bool waitFor(const std::function<bool()>& f, int ms = 8000) {
    using Clock = std::chrono::steady_clock;
    Nap nap;
    for (const auto end = Clock::now() + std::chrono::milliseconds(ms); Clock::now() < end;) {
        if (f()) return true;
        nap();
    }
    return false;
}

// A free port, different in every run
inline u16 bindSomewhere(Socket& s) {
    std::random_device random;
    for (int i = 0; i < 200; i++) {
        const u16 port = u16(20000 + random() % 20000);
        if (s.bind(kLocal, port)) return port;
    }
    throw Error("no free port");
}

// Answers one caller after another: reads a whole web request, sends the
// answer in pieces of the given size and hangs up.
class WebServer {
public:
    explicit WebServer(std::vector<std::string> answers, size_t piece = 1 << 20) : listener_(SOCK_STREAM) {
        port = bindSomewhere(listener_);
        listener_.listen();
        thread_ = std::thread([this, answers, piece] {
            for (const std::string& a : answers) serve(a, piece);
        });
    }
    ~WebServer() {
        quit_ = true;
        thread_.join();
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port) + path; }
    std::string request(size_t i) {
        waitFor([&] { return served > i; });
        std::lock_guard<std::mutex> g(lock_);
        return i < requests_.size() ? requests_[i] : "";
    }

    u16 port = 0;
    std::atomic<size_t> calls{0}, served{0};

private:
    void serve(const std::string& answer, size_t piece) {
        std::unique_ptr<Socket> s;
        while (!quit_ && !(s = listener_.accept())) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!s) return;
        calls++;
        std::string in;
        u8 b[4096];
        Nap nap;
        while (!quit_) {
            const int n = s->receive(b, sizeof b);
            if (n == 0 || n == -2) break;
            if (n > 0) in.append(b, b + n);
            const size_t head = in.find("\r\n\r\n"), length = in.find("Content-Length: ");
            if (head != std::string::npos && in.size() >= head + 4 + (length < head ? std::stoul(in.substr(length + 16)) : 0)) break;
            if (n < 0) nap();
        }
        {
            std::lock_guard<std::mutex> g(lock_);
            requests_.push_back(in);
        }
        served++;
        for (size_t at = 0; at < answer.size() && !quit_;) {
            const int n = s->send(reinterpret_cast<const u8*>(answer.data()) + at, std::min(piece, answer.size() - at));
            if (n == -2) return;
            if (n > 0) at += size_t(n);
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        s->end();
        // Hanging up too early would throw away what is still on its way.
        waitFor([&] { const int n = s->receive(b, sizeof b); return quit_ || n == 0 || n == -2; }, 3000);
    }

    Socket listener_;
    std::atomic<bool> quit_{false};
    std::mutex lock_;
    std::vector<std::string> requests_;
    std::thread thread_;
};

} // namespace mpx
